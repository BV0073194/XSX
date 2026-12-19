"""Independent, read-only RSA comparison. A match cannot select a boot provider."""
import json
import subprocess
from pathlib import Path


def classify(code, log):
    if code == 9:
        if "Cannot import a 4096-bit CNG RSA public blob" in log:
            return "IMPORT_REJECTED"
        if "Header signature did not verify against supplied key" in log:
            return "MISMATCH"
    if code == 10 and "[WAIT] Publisher trust unprovisioned" in log:
        if "Header signatures unchecked. No public key supplied." in log:
            return "UNCHECKED"
        if "Header signatures matched the supplied public key." in log:
            return "COMPARISON_MATCH"
    return "ERROR"


def decision_states(status):
    sig = {
        "UNCHECKED": "KEY_UNAVAILABLE",
        "COMPARISON_MATCH": "SIGNATURE_MATCHED",
        "MISMATCH": "SIGNATURE_INVALID",
        "IMPORT_REJECTED": "SIGNATURE_INVALID",
    }.get(status, "KEY_UNAVAILABLE")
    media = "PLATFORM_UNAVAILABLE" if status == "ERROR" else "MEDIA_VERIFIED"
    return {
        "media": media,
        "signature": sig,
        "publisher": "PUBLISHER_UNTRUSTED",
        "platform": "PLATFORM_UNAVAILABLE",
    }


def probe(app, out, key, events):
    root = out.parents[1]
    report = {}
    def run(name, args):
        result = subprocess.run(args, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                timeout=60, creationflags=subprocess.CREATE_NO_WINDOW)
        (out / (name+".log")).write_bytes(result.stdout)
        return result.returncode, result.stdout.decode(errors="replace")

    def emit(name, status):
        report[name] = status
        (out/"authentication.json").write_text(json.dumps(report, indent=2))
        events.put((f"VERIFY {name} {status}", None))

    try:
        code, log = run("synthetic", [app.with_name("xvd_signature_test.exe")])
        emit("selftest", "PASS" if code == 0 and "Synthetic RSA-4096 PSS header verified" in log else "ERROR")
        cmd = [app, "xbox-boot", root/"build/recovery.ntfs"]
        lab = root/"build/m21/lab-kernel.pub"
        if lab.is_file():
            code, log = run("isolation", cmd+["--public-key", lab])
            emit("isolation", "PASS" if classify(code,log)=="IMPORT_REJECTED" else "ERROR")
        else:
            emit("isolation", "NO_LAB_KEY")
        if key:
            cmd += ["--public-key", Path(key).resolve()]
        code, log = run("comparison", cmd)
        report["comparison_exit"] = code
        header_status = classify(code, log)
        states = decision_states(header_status)
        report["states"] = states
        emit("headers", header_status)
        for comp, state_name in states.items():
            events.put((f"STATE XBOX {comp} {state_name}", None))
    except (OSError, subprocess.TimeoutExpired) as exc:
        events.put(("VERIFY failure ERROR", None))
        (out/"error.txt").write_text(str(exc))
