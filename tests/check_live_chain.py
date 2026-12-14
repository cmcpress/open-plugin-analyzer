# SPDX-License-Identifier: AGPL-3.0-only
import pathlib
import subprocess
import sys
import tempfile
import time

probe, plugin = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="opa-chain-live-") as directory:
    root = pathlib.Path(directory)
    args = [probe, "--chain-session-vst3", "48000", "512", "4096", "-18", "1000", str(root),
            "--stage", plugin, "0", "-", "0", "--stage", plugin, "0", "-", "0"]
    logfile = root / "worker.log"
    with logfile.open("wb") as log:
        process = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT)
        def wait(name):
            end = time.monotonic() + 20
            p = root / name
            while time.monotonic() < end:
                if p.exists():
                    return p
                if process.poll() is not None:
                    raise RuntimeError("Worker exited before " + name)
                time.sleep(.05)
            raise RuntimeError("Timed out waiting for " + name)
        try:
            wait("ready")
            for options in ("", " stereo-broadband", ""):
                request = root / "request.tmp"
                request.write_text("tone 48000 512 4096 -18 1000" + options + "\n")
                request.rename(root / "request")
                response = wait("response")
                data = response.read_text()
                response.unlink()
                assert data.startswith("ok\n"), data[:300]
                if options:
                    assert "stereo_end=1" in data
                    rows = [l.split("=",1)[1].split(",") for l in data.splitlines() if l.startswith("stereo_point=")]
                    assert rows and all(abs(float(row[2])+12.04119983)<.01 for row in rows if int(row[0]) in (0,3,4,7))
                else:
                    gain = float(next(l.split("=",1)[1] for l in data.splitlines() if l.startswith("gain_db=")))
                    assert abs(gain+12.04119983)<.001, gain
            (root / "close").write_text("close\n")
            assert process.wait(timeout=20)==0
            assert all((root / f"stage-{i}.state").stat().st_size>0 for i in range(2))
            assert "chain_state_saved=1" in logfile.read_text(errors="replace")
        except Exception:
            print(logfile.read_text(errors="replace")[-8000:])
            raise
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
