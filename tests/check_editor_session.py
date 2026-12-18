# SPDX-License-Identifier: AGPL-3.0-only
import pathlib
import subprocess
import sys
import tempfile
import time

probe, mode, plugin = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix="opa-editor-") as tmp:
    root = pathlib.Path(tmp)
    args = [probe, mode, plugin, "0", str(root)]
    if mode == "--session-vst3":
        args.append(str(root / "plugin.state"))
    else:
        args.extend(["--param", "7", "0.25", "--save-state", str(root / "plugin.state")])
    with (root / "worker.log").open("wb") as log:
        process = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT)
        def await_file(name):
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError("Worker exited before " + name)
                p = root / name
                if p.exists():
                    return p
                time.sleep(.05)
            raise RuntimeError("Timeout waiting for " + name)
        try:
            await_file("ready")
            for mode_request in ("tone", "linear", *("linear broadband",)*12, "tone imd", "tone imd sweep", "tone imd pair map", "tone stereo", "tone stereo-broadband", "tone frequency-sweep", "tone spectrogram", "tone distortion-map", "tone scope", "tone dynamics ramp", "tone dynamics step", "tone noise", "tone reverb", "tone"):
                request = root / "request.tmp"
                request.write_text(mode_request.split()[0] + " 48000 512 16384 -18 1000" + (" reverb 1 3 0.1" if mode_request == "tone reverb" else " noise 0 4 3 0.1" if mode_request == "tone noise" else " dynamics-ramp -60 0 0.1 0.1 0.1 3" if mode_request == "tone dynamics ramp" else " dynamics-step -36 -6 0.1 0.1 0.2 3" if mode_request == "tone dynamics step" else " scope 2 4 3" if mode_request == "tone scope" else " imd-pair-map 0 0 1 4 500 1000 3 10 5" if mode_request == "tone imd pair map" else " distortion-map 500 1000 3 -20 0 10 3" if mode_request == "tone distortion-map" else " spectrogram 20 20000 2 1024 4 3 1" if mode_request == "tone spectrogram" else " frequency-sweep 500 2000 6 2" if mode_request == "tone frequency-sweep" else " stereo-broadband" if mode_request == "tone stereo-broadband" else " stereo" if mode_request == "tone stereo" else " broadband" if "broadband" in mode_request else " imd-frequency-sweep 0 0 4 4 1000 2000 1 40 5" if mode_request == "tone imd sweep" else " imd 60 7000 4" if "imd" in mode_request else "") + "\n")
                request.rename(root / "request")
                response = await_file("response")
                data = response.read_text()
                response.unlink()
                assert data.startswith("ok\n"), data[:200]
                if mode_request == "tone":
                    gain = float(next(line.split("=")[1] for line in data.splitlines() if line.startswith("gain_db=")))
                    expected = -6.02059991 if mode == "--session-vst3" else -12.04119983
                    assert abs(gain - expected) < .001, gain
                elif mode_request == "tone reverb":
                    assert "reverb_end=1" in data and "reverb_samples=48000" in data
                    rows = [line.split("=",1)[1].split(",") for line in data.splitlines() if line.startswith("reverb_raw=")]
                    assert sum(len(row[1])//8 for row in rows) == 48000
                elif mode_request == "tone noise":
                    assert "noise_end=1" in data
                    rows = [line.split("=",1)[1].split(",") for line in data.splitlines() if line.startswith("noise_psd=")]
                    assert len(rows) == 8193 and all(float(row[1]) < 1e-20 for row in rows)
                elif mode_request in ("tone dynamics ramp", "tone dynamics step"):
                    assert "dynamic_capture_end=1" in data
                    rows = [line.split("=",1)[1].split(",") for line in data.splitlines() if line.startswith("dynamic_sample=")]
                    assert len(rows) == (300 if mode_request == "tone dynamics ramp" else 400)
                    expected_db = -6.02059991 if mode == "--session-vst3" else -12.04119983
                    assert all(abs(float(row[4]) - expected_db) < 1e-5 for row in rows)
                elif mode_request == "tone scope":
                    assert "scope_end=1" in data and "scope_samples=192" in data
                    rows = [line.split("=",1)[1].split(",") for line in data.splitlines() if line.startswith("scope_sample=")]
                    assert len(rows) == 192
                    expected = .5 if mode == "--session-vst3" else .25
                    assert all(abs(float(row[3]) - expected * float(row[2])) < 1e-6 for row in rows)
                elif mode_request == "tone distortion-map":
                    assert "distortion_map_end=1" in data
                    rows = [line.split("=", 1)[1].split(",") for line in data.splitlines() if line.startswith("distortion_map_cell=")]
                    assert len(rows) >= 9
                    assert {int(row[1]) for row in rows} == {3}
                    expected_db = -6.02059991 if mode == "--session-vst3" else -12.04119983
                    assert all(abs(float(row[3]) - expected_db) < 1e-5 for row in rows)
                elif mode_request == "tone spectrogram":
                    assert "spectrogram_end=1" in data
                    rows = [line.split("=", 1)[1].split(",") for line in data.splitlines() if line.startswith("spectrogram_row=")]
                    assert len(rows) > 300
                    assert all(int(row[0]) == i and len(row[1]) == 513 * 8 for i, row in enumerate(rows))
                elif mode_request == "tone frequency-sweep":
                    assert "frequency_sweep_end=1" in data
                    rows = [line.split("=", 1)[1].split(",") for line in data.splitlines() if line.startswith("frequency_sweep=")]
                    assert len(rows) >= 24
                    assert {int(row[0]) for row in rows} == {3, 4}
                    expected_db = -6.02059991 if mode == "--session-vst3" else -12.04119983
                    assert all(abs(float(row[2]) - expected_db) < 1e-5 for row in rows)
                elif mode_request in ("tone stereo", "tone stereo-broadband"):
                    assert "stereo_end=1" in data
                    expected = .5 if mode == "--session-vst3" else .25
                    seen = set()
                    for line in data.splitlines():
                        if line.startswith("stereo_point="):
                            path, hz, db, phase, unwrapped, re, im, valid = line.split("=")[1].split(",")
                            path = int(path)
                            seen.add(path)
                            assert abs(complex(float(re), float(im)) - (expected if path in (0, 3, 4, 7) else 0)) < 1e-6, line
                    assert seen == set(range(8)), seen
                elif mode_request == "tone imd":
                    assert "imd_end=1" in data and "imd_product=" in data
                    total = float(next(line.split("=")[1] for line in data.splitlines() if line.startswith("imd_total_ratio=")))
                    assert total < 1e-6, total
                elif mode_request == "tone imd pair map":
                    assert "imd_end=1" in data and "imd_sweep_kind=4" in data and "imd_sweep_completed=6" in data
                    rows = [line.split("=",1)[1].split(",") for line in data.splitlines() if line.startswith("imd_pair_cell=")]
                    assert len(rows) >= 3
                    assert all(float(row[6]) < 1e-6 for row in rows)
                elif mode_request == "tone imd sweep":
                    assert "imd_end=1" in data and "imd_sweep_valid=2" in data, data[:400]
                else:
                    assert "response_end=1" in data
                    if "broadband" in mode_request:
                        assert "response_method=broadband" in data
            (root / "close").touch()
            assert process.wait(timeout=15) == 0
            if mode == "--session-clap":
                restored = subprocess.check_output([probe, "--clap", plugin, "0", "--state", str(root / "plugin.state")], text=True, timeout=20)
                gain = float(next(line.split("=")[1] for line in restored.splitlines() if line.startswith("gain_db=")))
                assert abs(gain + 12.04119983) < .001, gain
        except Exception:
            process.kill()
            process.wait()
            log.flush()
            print((root / "worker.log").read_text(errors="replace"))
            raise
