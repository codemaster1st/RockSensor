from pathlib import Path
import hashlib, os, subprocess, re, sys

root = Path(__file__).resolve().parents[1]
os.chdir(root)
env = dict(os.environ, QT_QPA_PLATFORM="offscreen", PYTHONIOENCODING="utf-8")
dis = Path(sys.argv[1]) if len(sys.argv)>1 else Path("D:/ti/ccs2020/ccs/tools/compiler/ti-cgt-c2000_22.6.2.LTS/bin/dis2000.exe")
for b in ["V2", "V3"]:
    stem = f"RockSensor_{b}_Dual_TickFix_Flash"
    base = root/"release"/stem
    target = base.with_suffix(".out")
    data = target.read_bytes()
    mp = base.with_suffix(".map").read_text(encoding="utf-8",errors="replace")
    assert target.name in mp
    assert data == (root/"RockSensor_DSP/build"/b/target.name).read_bytes()
    assert re.search(r'ENTRY POINT SYMBOL:\s+"code_start"\s+address:\s+0033fff6',mp,re.I)
    assert re.search(r'00320000\s+_RamfuncsLoadStart',mp)
    assert re.search(r'00008000\s+_RamfuncsRunStart',mp)
    assert ("_DualCaptureService" in mp)==(b=="V3")
    assert ("_DualPlayback" in mp)==(b=="V3")
    assert ("_DualPoll" in mp)==(b=="V2")
    for symbol in ["dual_role","dual_run","dual_phase","dual_seq","dual_saved","dual_error","link_errors","peer_error",
                   "drdy_edges","first_cycles","span_cycles","discard_cycles","sync_width_cycles"]:
        assert "_g_"+symbol in mp
    asm = subprocess.check_output([dis,target]).decode("ascii",errors="replace")
    for label in ("_ReadBurst","_TriggerAndRead","_cpu_timer0_isr"):
        assert re.search(r"^00008[0-3][0-9a-f]{2}\s+"+label+r":", asm, re.M|re.I)
    burst = asm.split("_ReadBurst:",1)[1].split("_TriggerAndRead:",1)[0]
    assert "LCR " not in burst
    print(f"PASS  {b}  code_start 0x0033FFF6  RAM hot path  role and Watch symbols  SHA256 {hashlib.sha256(data).hexdigest()}",flush=True)
subprocess.run([sys.executable, "-B", "-m","unittest","discover","-s","tests"], cwd=root/"RockSensor_PC",env=env,check=True)
