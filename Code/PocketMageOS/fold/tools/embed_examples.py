"""Bundle the two SDK packages for the current runtime without provisioning user storage."""
from pathlib import Path
import sys
import tempfile

sdk, target, compiler, output = sys.argv[1:]
sys.path.insert(0, sdk)
from build_app import build

with tempfile.TemporaryDirectory() as tmp, Path(output).open("w") as out:
    out.write("#include <string_view>\nnamespace fold {\n")
    for name in ("hello", "chinese_note"):
        archive = Path(tmp) / (name + ".tar")
        build(Path(sdk) / "examples" / name, target, archive, compiler)
        out.write(f"static const unsigned char {name}[] = {{\n")
        data = archive.read_bytes()
        for i in range(0, len(data), 32):
            out.write(",".join(str(b) for b in data[i:i + 32]) + ",\n")
        out.write("};\n")
    out.write("std::string_view bundledExample(bool note) {\n"
              "return note ? std::string_view((const char*)chinese_note,sizeof(chinese_note))"
              " : std::string_view((const char*)hello,sizeof(hello));\n}\n}\n")
