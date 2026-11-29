"""Paylasilan EFW orneklerinden tekrar uretilebilir bes bozuk girdi hazirlar."""
import argparse
import hashlib
import importlib.util
import json
import shutil
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, utils


def load_verifier(path):
    spec = importlib.util.spec_from_file_location("efw_reference_verifier", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.verify


def signature_valid(data, key, offset, message):
    r = int.from_bytes(data[offset:offset + 32], "big")
    s = int.from_bytes(data[offset + 32:offset + 64], "big")
    try:
        key.verify(utils.encode_dss_signature(r, s), message, ec.ECDSA(hashes.SHA256()))
        return True
    except InvalidSignature:
        return False


def build_vectors(reference, output):
    examples = output / "examples"
    invalid = output / "invalid"
    verifier_path = output / "tools" / "verify_example.py"
    examples.mkdir(parents=True, exist_ok=True)
    invalid.mkdir(exist_ok=True)
    verifier_path.parent.mkdir(exist_ok=True)
    for name in ["raw.efw", "lzma.efw", "thumb.efw", "synthetic.bin", "TEST_ONLY_public.pem"]:
        shutil.copyfile(reference / "examples" / name, examples / name)
    shutil.copyfile(reference / "tools" / "verify_example.py", verifier_path)
    script = Path(__file__).resolve()
    if script != (output / script.name).resolve():
        shutil.copyfile(script, output / script.name)
    verify = load_verifier(verifier_path)
    public_path = examples / "TEST_ONLY_public.pem"
    raw_path = examples / "synthetic.bin"
    valid_results = [verify(examples / name, public_path, raw_path)
                     for name in ["raw.efw", "lzma.efw", "thumb.efw"]]
    source = (examples / "raw.efw").read_bytes()
    cases = [
        ("truncated_header", None, 255, ValueError),
        ("truncated_payload", None, len(source) - 1, ValueError),
        ("payload_bitflip", 256, None, InvalidSignature),
        ("identity_signature_bitflip", 192, None, InvalidSignature),
        ("package_signature_bitflip", 64, None, InvalidSignature),
    ]
    key = serialization.load_pem_public_key(public_path.read_bytes())
    results = []
    for name, offset, keep_length, error_type in cases:
        data = bytearray(source)
        mutation = {"operation": "truncate", "keep_bytes": keep_length}
        if offset is None:
            del data[keep_length:]
        else:
            mutation = {"operation": "xor", "offset": offset, "mask": 1,
                        "before": data[offset], "after": data[offset] ^ 1}
            data[offset] ^= 1
        path = invalid / (name + ".efw")
        path.write_bytes(data)
        try:
            verify(path, public_path, raw_path)
        except error_type as error:
            result = {"case": name, "file": path.relative_to(output).as_posix(),
                      "mutation": mutation, "file_size": len(data),
                      "sha256": hashlib.sha256(data).hexdigest(),
                      "expected": "REJECT", "observed": type(error).__name__, "detail": str(error)}
        else:
            raise AssertionError(f"Bozuk dosya reddedilmedi: {name}")
        if len(data) >= 256:
            result["identity_signature_valid"] = signature_valid(
                data, key, 192, b"TROIKA-FW-ID-V1\0" + data[128:192])
            result["package_signature_valid"] = signature_valid(
                data, key, 64, b"TROIKA-EFW-V1\0" + data[:64] + bytes(64) + data[128:])
        results.append(result)
    report = {"source": "examples/raw.efw", "source_size": len(source),
              "source_sha256": hashlib.sha256(source).hexdigest(),
              "offset_origin": "zero-based EFW file offsets", "valid": valid_results,
              "invalid": results}
    (output / "verification_results.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=True) + "\n", encoding="utf-8")
    files = {str(path.relative_to(output).as_posix()): hashlib.sha256(path.read_bytes()).hexdigest()
             for path in sorted(output.rglob("*"))
             if path.is_file() and path.name != "manifest.json" and "__pycache__" not in path.parts}
    (output / "manifest.json").write_text(json.dumps(files, indent=2) + "\n", encoding="utf-8")
    print(f"PASS: {len(valid_results)} valid, {len(results)} invalid; {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    build_vectors(args.reference.resolve(), args.output.resolve())
