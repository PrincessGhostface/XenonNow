r"""Builds XBMC-360's C89 FFmpeg 1.2 (deps\XBMC-360\libraries\ffmpeg, see tools\fetch_deps.cmd) into static libraries
with the Xbox 360 SDK: build\ffmpeg\avcodec.lib, avutil.lib and pthreads.lib.

The file lists, defines, forced includes and include folders come from XBMC-360's own Xbox projects (vcproj\*\*.vcxproj).
XenonNow only registers the H.264 decoder, so the linker drops the other codecs.

  python -I tools\build_ffmpeg.py
"""
import glob
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FFMPEG = os.path.join(ROOT, "deps", "XBMC-360", "libraries", "ffmpeg")
VCPROJ = os.path.join(FFMPEG, "vcproj")
OUT = os.path.join(ROOT, "build", "ffmpeg")
XDK = os.environ.get("XDK", r"D:\XDK\full\XDK")
TP = os.path.join(XDK, "TechPreview", "Jul12Compiler")

COMMON = ["/nologo", "/c", "/Ox", "/Oi", "/GF", "/Gy", "/GS-", "/MT", "/W0", "/TC", "/MP",
          "/D", "WIN32", "/D", "NDEBUG", "/D", "_XBOX"]

LIBRARIES = [
    # name, project, extra flags
    ("avutil", r"libavutil\libavutil.vcxproj",
     ["/D", "HAVE_AV_CONFIG_H", "/FIconfig.h", "/wd4305", "/I", os.path.join(VCPROJ, "external", "include"), "/I", FFMPEG]),
    ("avcodec", r"libavcodec\libavcodec.vcxproj",
     ["/D", "HAVE_AV_CONFIG_H", "/FIlibavutil/intmath.h", "/FIconfig.h", "/wd4305", "/I", FFMPEG, "/I", os.path.join(VCPROJ, "external", "zlib"),
      "/I", os.path.join(VCPROJ, "external", "include")]),
    ("pthreads", r"pthreads\pthreads.vcxproj",
     ["/D", "_LIB", "/D", "HAVE_CONFIG_H", "/D", "PTW32_STATIC_LIB", "/I", os.path.join(VCPROJ, "external", "pthreads")]),
]


def sources(project):
    path = os.path.join(VCPROJ, project)
    text = open(path, encoding="utf-8", errors="replace").read()
    folder = os.path.dirname(path)
    return [os.path.normpath(os.path.join(folder, item)) for item in re.findall(r'<ClCompile Include="([^"]+)"', text)]


def run(command):
    result = subprocess.run(command, capture_output=True, text=True)
    errors = [line for line in result.stdout.splitlines() if " error " in line or "fatal error" in line]
    for line in errors[:30]:
        print(line)
    return result.returncode == 0


def main():
    env = os.environ
    env["PATH"] = os.path.join(TP, "bin", "win32") + ";" + os.path.join(XDK, "bin", "win32") + ";" + env["PATH"]
    env["INCLUDE"] = os.path.join(TP, "include", "xbox") + ";" + os.path.join(XDK, "include", "xbox")
    env["LIB"] = os.path.join(TP, "lib", "xbox") + ";" + os.path.join(XDK, "lib", "xbox")
    for name, project, flags in LIBRARIES:
        library = os.path.join(OUT, name + ".lib")
        if os.path.exists(library):
            print(name + ".lib is built")
            continue
        files = sources(project)
        if name == "avcodec":
            # XenonNow's own VMX128 versions of the hottest decoder functions (hooked in by xbmc360-h264-vmx.patch)
            files += sorted(glob.glob(os.path.join(ROOT, "vmx", "*.c")))
        # Same file names in different folders (libavcodec\ppc\...) get their own object folder
        groups = {}
        for path in files:
            groups.setdefault(os.path.dirname(path), []).append(path)
        objects = []
        print("Building %s: %d files" % (name, len(files)))
        for index, (folder, group) in enumerate(sorted(groups.items())):
            target = os.path.join(OUT, name, str(index))
            os.makedirs(target, exist_ok=True)
            if not run(["cl"] + COMMON + flags + ["/Fo" + target + "\\"] + group):
                sys.exit("compiling %s failed" % folder)
            objects += [os.path.join(target, os.path.splitext(os.path.basename(p))[0] + ".obj") for p in group]
        response = os.path.join(OUT, name + ".rsp")
        open(response, "w").write("\n".join('"%s"' % o for o in objects))
        if not run(["lib", "/nologo", "/OUT:" + library, "@" + response]):
            sys.exit("lib %s failed" % name)
        print("Built " + library)


if __name__ == "__main__":
    main()
