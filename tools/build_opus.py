r"""Builds libopus 1.5.2 (deps\opus-1.5.2, see tools\fetch_deps.cmd) into build\opus\opus.lib with the Xbox 360 SDK.

The file lists come from libopus's own celt_sources.mk, silk_sources.mk and opus_sources.mk (floating point build).
XenonNow only calls the decoder, so the linker drops the encoder.

  python -I tools\build_opus.py
"""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OPUS = os.path.join(ROOT, "deps", "opus-1.5.2")
OUT = os.path.join(ROOT, "build", "opus")
XDK = os.environ.get("XDK", r"D:\XDK\full\XDK")
TP = os.path.join(XDK, "TechPreview", "Jul12Compiler")

FLAGS = ["/nologo", "/c", "/Ox", "/Oi", "/GF", "/Gy", "/GS-", "/MT", "/W0", "/TC", "/MP",
         "/D", "WIN32", "/D", "NDEBUG", "/D", "_XBOX", "/D", "OPUS_BUILD", "/D", "USE_ALLOCA",
         "/D", "inline=__inline"]
INCLUDES = ["include", "celt", "silk", os.path.join("silk", "float"), "src"]
LISTS = [("celt_sources.mk", ["CELT_SOURCES"]), ("silk_sources.mk", ["SILK_SOURCES", "SILK_SOURCES_FLOAT"]),
         ("opus_sources.mk", ["OPUS_SOURCES", "OPUS_SOURCES_FLOAT"])]


def variables(path):
    """name -> list of files from a makefile fragment of NAME = a.c \\ b.c ... blocks"""
    found = {}
    text = open(path, encoding="utf-8").read().replace("\\\n", " ")
    for line in text.splitlines():
        match = re.match(r"\s*(\w+)\s*=\s*(.*)", line)
        if match:
            found[match.group(1)] = match.group(2).split()
    return found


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
    library = os.path.join(OUT, "opus.lib")
    files = []
    for name, keys in LISTS:
        found = variables(os.path.join(OPUS, name))
        for key in keys:
            files += [os.path.normpath(os.path.join(OPUS, f)) for f in found[key]]
    # tools\opus-xbox stands in for the intrin.h the Xbox 360 SDK doesn't have
    includes = ["/I", os.path.join(ROOT, "tools", "opus-xbox")]
    for folder in INCLUDES:
        includes += ["/I", os.path.join(OPUS, folder)]
    # Same file names in different folders get their own object folder
    groups = {}
    for path in files:
        groups.setdefault(os.path.dirname(path), []).append(path)
    objects = []
    print("Building opus: %d files" % len(files))
    for index, (folder, group) in enumerate(sorted(groups.items())):
        target = os.path.join(OUT, str(index))
        os.makedirs(target, exist_ok=True)
        if not run(["cl"] + FLAGS + includes + ["/Fo" + target + "\\"] + group):
            sys.exit("compiling %s failed" % folder)
        objects += [os.path.join(target, os.path.splitext(os.path.basename(p))[0] + ".obj") for p in group]
    response = os.path.join(OUT, "opus.rsp")
    open(response, "w").write("\n".join('"%s"' % o for o in objects))
    if not run(["lib", "/nologo", "/OUT:" + library, "@" + response]):
        sys.exit("lib opus failed")
    print("Built " + library)


if __name__ == "__main__":
    main()
