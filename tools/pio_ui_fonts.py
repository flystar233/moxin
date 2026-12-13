"""PlatformIO pre-build hook, shared by pcb1 and pcb1_serial."""
from pathlib import Path
import runpy

Import("env")
root = Path(env.subst("$PROJECT_DIR"))
out = root / ".pio" / "ui_fonts" / env.subst("$PIOENV")
runpy.run_path(str(root / "tools" / "ui_fonts.py"))["generate"](root, out / "ui_fonts_generated.h")
env.Append(CPPPATH=[str(out)])
