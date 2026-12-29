#!/usr/bin/env python3
"""Generate core vendor-driver trampolines from the installed NDK headers."""
import pathlib
import re
import sys

include, output = map(pathlib.Path, sys.argv[1:])
out = ['// Generated from NDK EGL/GLES core declarations; do not check in.\n',
       '#include <EGL/egl.h>\n#include <GLES2/gl2.h>\n#include <dlfcn.h>\n',
       '#include <pthread.h>\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n',
       'static pthread_once_t once=PTHREAD_ONCE_INIT;\nstatic void *driver;\n',
       'static void load(void) {\n',
       ' const char *name=getenv("AC_RENDER_FD") ? "libGLES_sf.so" : "libGLES_codec.so";\n',
       ' driver=dlopen(name,RTLD_NOW|RTLD_LOCAL);\n',
       ' if (!driver) { fprintf(stderr,"Container EGL dispatch: %s: %s\\n",name,dlerror()); abort(); }\n}\n',
       'static void *lookup(const char *name) {\n pthread_once(&once,load);\n',
       ' void *p=dlsym(driver,name);\n',
       ' if (!p) { __eglMustCastToProperFunctionPointerType (*get)(const char *)=dlsym(driver,"eglGetProcAddress");\n',
       '  if (get) p=(void *)get(name); }\n return p;\n}\n',
       'static void *required(const char *name) { void *p=lookup(name);\n',
       ' if (!p) { fprintf(stderr,"Container EGL dispatch: missing %s\\n",name); abort(); } return p; }\n',
       '__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name) {\n',
       ' return name ? (__eglMustCastToProperFunctionPointerType)lookup(name) : NULL; }\n']
for path, prefix, call in [('EGL/egl.h','EGLAPI','EGLAPIENTRY'),('GLES2/gl2.h','GL_APICALL','GL_APIENTRY')]:
    source=(include/path).read_text()
    if path.startswith('EGL/'):
        # Exporting a 1.5 trampoline makes Android's loader select it even when
        # the selected backend is the existing 1.4 SF implementation.
        source=source.split('#ifndef EGL_VERSION_1_5')[0]
    count=0
    for ret, name, args in re.findall(rf'{prefix}\s+([^;]+?)\s*{call}\s+(\w+)\s*\(([^;]*?)\);', source):
        if name=='eglGetProcAddress':
            continue
        names=[]
        if args.strip()!='void':
            for arg in args.split(','):
                found=re.search(r'(\w+)\s*(?:\[.*\])?$',arg.strip())
                if not found:
                    raise SystemExit('cannot parse '+arg)
                names.append(found[1])
        out.append(f'{ret} {name}({args}) {{ return ((__typeof__(&{name}))required("{name}"))({", ".join(names)}); }}\n')
        count+=1
    print(path,count,'trampolines')
output.write_text(''.join(out))
