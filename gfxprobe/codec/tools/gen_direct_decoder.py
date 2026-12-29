#!/usr/bin/env python3
import re, sys, pathlib
root = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent / 'gfxstream'
proc = (root/'host/gl/gles2_dec/gles2_server_proc.h').read_text()
dec = (root/'host/gl/gles2_dec/gles2_dec.cpp').read_text()
typedefs = {}
for m in re.finditer(r'typedef\s+(.+?)\s*\(gles2_APIENTRY\s+\*(\w+)\)\s*\(([^;]*?)\);', proc, re.S):
    ret, name, args = m.group(1).strip(), m.group(2), m.group(3).strip()
    typedefs[name] = (ret, args)
names = sorted(set(re.findall(r'this->(\w+)_dec\(this', dec)))
def split_args(s):
    s=s.strip()
    if not s or s == 'void': return []
    out=[]; depth=0; start=0
    for i,ch in enumerate(s):
        if ch in '([<': depth+=1
        elif ch in ')]>': depth-=1
        elif ch==',' and depth==0:
            out.append(s[start:i].strip()); start=i+1
    out.append(s[start:].strip())
    return out
out=[]
out.append('// Generated from host/gl/gles2_dec/gles2_dec.cpp + gles2_server_proc.h\n')
out.append('// Direct native-GLES bindings for decoder callbacks.\n')
out.append('#include \"gles2_opcodes.h\"\nnamespace gfxstream {\nnamespace {\n')
for name in names:
    t_with = name + '_server_proc_t'
    t_without = name + '_dec_server_proc_t'
    if t_with not in typedefs or t_without not in typedefs:
        raise SystemExit(f'missing typedef for {name}: {t_with} {t_without}')
    ret, args_with = typedefs[t_with]
    ret2, args_without = typedefs[t_without]
    args = split_args(args_with)
    if not args:
        raise SystemExit(f'no ctx in {t_with}')
    rest = args[1:]
    # Sanity: count matches no-ctx signature
    if len(split_args(args_without)) != len(rest):
        raise SystemExit(f'arg mismatch for {name}: {args_with} vs {args_without}')
    params = ', '.join(f'{typ} p{i}' for i, typ in enumerate(rest))
    sig = f'void* ctx' + (', ' + params if params else '')
    callargs = ', '.join(f'p{i}' for i in range(len(rest)))
    retkw = '' if ret == 'void' else 'return '
    out.append(f'static {ret} gles2_APIENTRY direct_{name}({sig}) {{\n')
    out.append(f'    auto* self = static_cast<gles2_decoder_context_t*>(ctx);\n')
    fallback = 'return;' if ret == 'void' else 'return {};'
    out.append(f'    if (!self->{name}) {{\n')
    out.append(f'        if (self->onUnsupportedOpcode) self->onUnsupportedOpcode(self, "{name}");\n')
    out.append(f'        {fallback}\n    }}\n')
    out.append(f'    {retkw}self->{name}({callargs});\n')
    out.append('}\n')
out.append('}  // namespace\n')
out.append('void install_direct_decoder_wrappers(gles2_decoder_context_t* c) {\n')
for name in names:
    out.append(f'    c->{name}_dec = direct_{name};\n')
out.append('}\n')
# Refuse unsupported/pointer/foreign-handle opcodes before native dispatch.
# ES2 core only for this component version. Add extensions after implementing
# their object/handle semantics, rather than accepting arbitrary EGL pointers.
core_header = (root/'third_party/opengl/include/GLES2/gl2.h').read_text()
core = set(re.findall(r'GL_APICALL[^;]+?GL_APIENTRY\s+(gl\w+)\s*\(', core_header))
ours = (pathlib.Path(__file__).resolve().parent.parent/'src/direct_decoder.cpp').read_text()
helpers = set(re.findall(r'^    (gl\w+) = &direct', ours, re.M))
helpers &= {'glGetError_dec', 'glShaderString', 'glVertexAttribPointerData',
            'glVertexAttribPointerOffset', 'glDrawElementsData', 'glDrawElementsOffset',
            'glFinishRoundTrip', 'glGetCompressedTextureFormats'}
callbacks = {'onInvalidParam', 'onUnsupportedOpcode', 'onOutOfMemory'}
out.append('bool supports_direct_packet(gles2_decoder_context_t* c, uint32_t opcode) {\n    switch (opcode) {\n')
accepted = 0
for opcode, body in re.findall(r'case (OP_\w+): \{(.*?)(?=\n\t\tcase |\n\t\tdefault:)', dec, re.S):
    calls = set(re.findall(r'this->(\w+)\(', body)) - callbacks
    if not calls or 'rejecting unsupported opcode' in body:
        continue
    native = {name.removesuffix('_dec') for name in calls if name not in helpers}
    if not native <= core:
        continue
    fields = calls | native
    out.append(f'    case {opcode}: return ' + ' && '.join('c->'+name for name in sorted(fields)) + ';\n')
    accepted += 1
out.append('    default: return false;\n    }\n}\n')
out.append('}  // namespace gfxstream\n')
path = pathlib.Path(sys.argv[2])
path.write_text(''.join(out))
print(f'generated {len(names)} wrappers, {accepted} permitted ES2/helper opcodes -> {path}')
