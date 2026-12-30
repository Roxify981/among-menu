"""Adds an LC_LOAD_DYLIB for the tweak to the app's main Mach-O binary."""
import sys
import lief

exe, lib = sys.argv[1], sys.argv[2]
fat = lief.MachO.parse(exe)
if fat is None:
    sys.exit("could not parse " + exe)
binary = fat.at(0) if hasattr(fat, "at") else fat

if any(l.name == lib for l in binary.libraries):
    print("    already injected")
    sys.exit(0)

try:
    binary.remove_signature()  # the signing tool re-signs later
except Exception:
    pass
binary.add_library(lib)
fat.write(exe)
print("    injected", lib)
