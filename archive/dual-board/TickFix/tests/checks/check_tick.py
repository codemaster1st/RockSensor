"""Check TI C28x CGT 22.6.2.LTS output, including the actual Timer0 read inside Delay_nMS.
Run with python checks/check_tick.py "path/to/dis2000.exe" [one.out ...].
Without .out arguments, inspect both packaged release files. No hardware access.
"""
from pathlib import Path
import re
import subprocess
import sys

def require(ok, msg):
    if not ok:
        raise ValueError(msg)

def function(asm, label):
    start = re.search(r"(?mi)^[0-9a-f]{8}\s+_" + label + r":", asm)
    require(start, "missing _" + label)
    return re.split(r"(?mi)^[0-9a-f]{8}\s+_[a-z_]\w*:", asm[start.end():], maxsplit=1)[0]

def check(dis, path):
    asm = subprocess.check_output([str(dis), "-q", str(path)]).decode("ascii", "replace").replace("\r", "")
    code = function(asm, "Delay_nMS")
    isr = function(asm, "cpu_timer0_isr")
    init = function(asm, "Init_Timer0")
    # This pattern deliberately checks code emitted by the pinned compiler.
    tick = re.search(r"MOVW\s+DP,\s*#(0x[0-9a-f]+)\s+\w+\s+\w+\s+\w+\s+\w+\s+ADDL\s+@(0x[0-9a-f]+),\s*ACC", isr, re.I)
    require(tick, "unknown Timer0 ISR machine code")
    dp, offset = tick.groups()
    addr = (int(dp, 16) << 6) + int(offset, 16)
    require(re.search(r"MOVW\s+DP,\s*#" + dp + r"\b", code), "Delay_nMS has no timer DP load")
    require(re.search(r"MOVL\s+XAR7,\s*@" + offset + r"\b", code), "initial Count load missing")
    loop = re.search(r"(?mi)^([0-9a-f]{8})\s+\w+\s+MOVL\s+P,\s*@" + offset + r"\b", code)
    branch = re.search(r"(?mi)^([0-9a-f]{8})\s+\w+\s+SB\s+(-\d+),\s*HI", code)
    require(loop and branch, "no repeated memory load in Delay_nMS")
    require(int(loop[1],16) == int(branch[1],16) + int(branch[2]), "loop skips the Count reload")
    require(re.search(r"SUBUL\s+P,\s*XAR7.*?CMPL\s+ACC,\s*P", code[loop.start():branch.start()], re.S), "bad delta compare")
    require(re.search(r"MOVW\s+DP,\s*#" + dp + r"\b.*?MOVB\s+ACC,\s*#0\b.*?MOVL\s+@" + offset + r",\s*ACC", init, re.S), "missing startup Count reset")
    print(f"PASS {path.name}  Timer0.Count 0x{addr:06x}  repeated read 0x{loop[1]}")
    return code

if __name__ == "__main__":
    root = Path(__file__).resolve().parents[1]
    dis = Path(sys.argv[1]) if len(sys.argv)>1 else Path("D:/ti/ccs2020/ccs/tools/compiler/ti-cgt-c2000_22.6.2.LTS/bin/dis2000.exe")
    files = [Path(x) for x in sys.argv[2:]] or [root/"release"/f"RockSensor_{b}_Dual_TickFix_Flash.out" for b in ("V3","V2")]
    errors = 0
    for f in files:
        try:
            check(dis, f)
        except ValueError as exc:
            print("FAIL", f.name, exc)
            errors += 1
    sys.exit(1 if errors else 0)
