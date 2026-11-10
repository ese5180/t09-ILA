"""Run the Memfault console relay or forward a saved XIAO chunk export."""
import argparse
import subprocess
from pathlib import Path
from releases import CLI, settings

parser = argparse.ArgumentParser(description=__doc__)
actions = parser.add_subparsers(dest="action", required=True)
console = actions.add_parser("console")
console.add_argument("serial")
console.add_argument("port")
forward = actions.add_parser("forward")
forward.add_argument("serial")
forward.add_argument("export", type=Path)
symbols = actions.add_parser("symbols")
symbols.add_argument("version")
symbols.add_argument("elf", type=Path)
args = parser.parse_args()
if args.action == "console":
    command = ["console", "--device-serial", args.serial, "--port", args.port]
    
# forwards exported chunks and uploads the matching ELF, 
# which gives Memfault the symbols needed to associate crash addresses with functions
elif args.action == "forward":
    command = ["post-chunk", "--device-serial", args.serial, "--encoding",
               "sdk_data_export", str(args.export)]
else:
    command = ["upload-mcu-symbols", "--software-type", "zephyr-fw",
               "--software-version", args.version, str(args.elf)]
env = settings()
env["PYTHONIOENCODING"] = "utf-8"
subprocess.run([str(CLI), *command], env=env, check=True)
