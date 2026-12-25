#!/usr/bin/env python3
# Copyright (c) 2026 n3kosempai
# SPDX-License-Identifier: Zlib
"""gl2sdlgpu: turns an OpenGL / OpenGL ES GLSL vertex+fragment pair into the GLSL 450 form SDL_gpu expects (used by wiiu-shaderc --gl).

Accepted: #version 100 / 110 / 120 (attribute, varying, gl_FragColor, texture2D) and 130..330 (in / out). Loose uniforms are the
point: OpenGL sets them one by one with glUniform*, SDL_gpu only has uniform buffers. So:

  * every non-sampler uniform goes into ONE uniform block per stage (vertex: set 1, fragment: set 3), in declaration order,
    std140. The application pushes that block with SDL_PushGPUVertexUniformData / SDL_PushGPUFragmentUniformData.
  * sampler uniforms get set 2 (fragment) or set 0 (vertex), binding = declaration order.
  * `uniform bool b` becomes an int member read as `(b != 0)` (a bool cannot be in a block); push 0 or 1 as a 32-bit integer.
  * vertex inputs get locations in declaration order (or --attrib name=N); varyings get matching locations by name;
    the fragment output gets location 0.

It prints the resulting layout (the contract with the application) on stderr unless --quiet. Not supported (reported as errors):
bvec/ivec uniforms inside blocks are fine, but structs/arrays of samplers, layout() qualifiers already present, geometry stages.
gl_FragCoord is NOT changed: in SDL_gpu its origin is the top-left corner, in OpenGL the bottom-left one.
"""
import re
import sys

SAMPLERS = ("sampler2D", "sampler3D", "samplerCube", "sampler2DArray")
PREC = r"(?:lowp|mediump|highp)\s+"


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


class Conv:
    def __init__(self, src, stage, attribs, vary):
        self.stage, self.attribs, self.vary = stage, attribs, vary
        self.src = strip_comments(src)
        m = re.search(r"^[ \t]*#version[ \t]+(\d+)[^\n]*\n", self.src, flags=re.M)
        if not m:
            raise SystemExit("gl2sdlgpu: the %s shader has no #version line" % stage)
        self.version = int(m.group(1))
        self.src = self.src[:m.start()] + self.src[m.end():]
        self.old = self.version < 130
        self.uniforms, self.samplers, self.ins, self.outs, self.macros = [], [], [], [], []
        self.legacy_out = False

    def run(self):
        s = self.src
        s = re.sub(r"^[ \t]*precision[^;\n]*;[ \t]*\n?", "", s, flags=re.M)
        decl = re.compile(r"^[ \t]*((?:flat|smooth|noperspective)\s+)?(uniform|attribute|varying|in|out)\s+(?:%s)?([A-Za-z_]\w*)\s+([^;{}()]+);[ \t]*\n?" % PREC, re.M)
        out_parts, last = [], 0
        for m in decl.finditer(s):
            interp, kind, typ, names = m.group(1) or "", m.group(2), m.group(3), m.group(4)
            if re.search(r"layout\s*\(", m.group(0)):
                continue
            out_parts.append(s[last:m.start()])
            last = m.end()
            for n in [x.strip() for x in names.split(",")]:
                nm = re.match(r"([A-Za-z_]\w*)\s*(\[[^\]]*\])?$", n)
                if not nm:
                    raise SystemExit("gl2sdlgpu: cannot parse the declaration '%s %s %s'" % (kind, typ, n))
                self.add(kind, interp, typ, nm.group(1), nm.group(2) or "")
        out_parts.append(s[last:])
        body = "".join(out_parts)
        if re.search(r"\blayout\s*\(", s):
            raise SystemExit("gl2sdlgpu: the %s shader already uses layout(); use it without --gl (it is already SDL_gpu style)" % self.stage)
        if self.old:
            body = re.sub(r"\btexture(2D|3D|Cube)\b", "texture", body)
            if self.stage == "frag":
                if re.search(r"\bgl_FragColor\b", body):
                    body = re.sub(r"\bgl_FragColor\b", "fragColor__", body)
                    self.outs.append(("", "vec4", "fragColor__", ""))
        return body

    def add(self, kind, interp, typ, name, arr):
        if kind == "attribute":
            kind = "in"
        if kind == "varying":
            kind = "out" if self.stage == "vert" else "in"
        if kind == "uniform":
            if typ in SAMPLERS:
                self.samplers.append((typ, name, arr))
            else:
                self.uniforms.append((typ, name, arr))
        elif kind == "in":
            self.ins.append((interp, typ, name, arr))
        else:
            self.outs.append((interp, typ, name, arr))

    def header(self):
        h, lay = ["#version 450"], []
        if self.uniforms:
            h.append("layout(std140, set = %d, binding = 0) uniform Uniforms_%s {" % (1 if self.stage == "vert" else 3, self.stage))
            for typ, name, arr in self.uniforms:
                if typ == "bool":
                    h.append("    int %s__i%s;" % (name, arr))
                    self.macros.append("#define %s (%s__i%s != 0)" % (name, name, "[0]" if arr else ""))
                    lay.append("  %-10s %s%s  (as int: 0 or 1)" % ("bool", name, arr))
                else:
                    h.append("    %s %s%s;" % (typ, name, arr))
                    lay.append("  %-10s %s%s" % (typ, name, arr))
            h.append("};")
        smp = []
        for i, (typ, name, arr) in enumerate(self.samplers):
            h.append("layout(set = %d, binding = %d) uniform %s %s%s;" % (2 if self.stage == "frag" else 0, i, typ, name, arr))
            smp.append("  binding %d  %s %s" % (i, typ, name))
        loc = []
        if self.stage == "vert":
            nxt = 0
            used = set(self.attribs.values())
            for interp, typ, name, arr in self.ins:
                if name in self.attribs:
                    n = self.attribs[name]
                else:
                    while nxt in used:
                        nxt += 1
                    n = nxt
                    used.add(n)
                self.attribs[name] = n
                h.append("layout(location = %d) in %s %s%s;" % (n, typ, name, arr))
                loc.append("  location %d  %s %s" % (n, typ, name))
            for interp, typ, name, arr in self.outs:
                n = len(self.vary)
                self.vary[name] = n
                h.append("layout(location = %d) %sout %s %s%s;" % (n, interp, typ, name, arr))
        else:
            for interp, typ, name, arr in self.ins:
                if name not in self.vary:
                    self.vary[name] = max(self.vary.values(), default=-1) + 1
                    sys.stderr.write("gl2sdlgpu: warning: the fragment input '%s' has no matching vertex output\n" % name)
                h.append("layout(location = %d) %sin %s %s%s;" % (self.vary[name], interp, typ, name, arr))
            for i, (interp, typ, name, arr) in enumerate(self.outs):
                h.append("layout(location = %d) out %s %s%s;" % (i, typ, name, arr))
        h.extend(self.macros)
        return "\n".join(h) + "\n", lay, smp, loc


def convert(vs_text, fs_text, forced_attribs):
    attribs, vary = dict(forced_attribs), {}
    res, report = {}, []
    for stage, text in (("vert", vs_text), ("frag", fs_text)):
        c = Conv(text, stage, attribs, vary)
        body = c.run()
        head, lay, smp, loc = c.header()
        res[stage] = head + "#line 1\n" + body
        report.append((stage, lay, smp, loc))
    return res, report


def main(argv):
    quiet, forced, args = False, {}, []
    i = 0
    while i < len(argv):
        if argv[i] == "--quiet":
            quiet = True
        elif argv[i] == "--attrib":
            k, _, v = argv[i + 1].partition("=")
            forced[k] = int(v)
            i += 1
        else:
            args.append(argv[i])
        i += 1
    if len(args) != 4:
        sys.exit("usage: gl2sdlgpu.py [--quiet] [--attrib name=N]... <in.vert> <in.frag> <out.vert> <out.frag>")
    res, report = convert(open(args[0]).read(), open(args[1]).read(), forced)
    open(args[2], "w").write(res["vert"])
    open(args[3], "w").write(res["frag"])
    # gl_FragCoord is not translated: warn even with --quiet, a silent flip would only show up as a wrong picture
    for path, stage in ((args[0], "vertex"), (args[1], "fragment")):
        if re.search(r"\bgl_FragCoord\b", strip_comments(open(path).read())):
            sys.stderr.write("gl2sdlgpu: warning: the %s shader reads gl_FragCoord. In SDL_gpu its origin is the TOP-left corner "
                             "(OpenGL: bottom-left): remove any 'height - y' / '1.0 - uv.y' flip made for OpenGL\n" % stage)
    if not quiet:
        e = sys.stderr.write
        e("gl2sdlgpu: layout the application must follow\n")
        for stage, lay, smp, loc in report:
            name = "vertex" if stage == "vert" else "fragment"
            if loc:
                e(" %s inputs (vertex buffer attributes):\n%s\n" % (name, "\n".join(loc)))
            if lay:
                e(" %s uniform block (std140; push with SDL_PushGPU%sUniformData, slot 0):\n%s\n" % (name, "Vertex" if stage == "vert" else "Fragment", "\n".join(lay)))
            if smp:
                e(" %s samplers (SDL_Bind%sSamplers, texture + sampler per binding):\n%s\n" % (name, "GPUFragment" if stage == "frag" else "GPUVertex", "\n".join(smp)))


if __name__ == "__main__":
    main(sys.argv[1:])
