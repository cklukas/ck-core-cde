#!/usr/bin/env python3
"""Sequential pure-C contracts against one installed shared filesystem C ABI.

Example (an explicitly selected candidate, never an implicit /usr/local pin):
  TMPDIR=/approved/task/scratch python3 check-sync-journal-root.py \
    --prefix /absolute/install --private-root /ownership-enforcing/task/root

Mac build scratch must be on S8T/PRO-BLADE; positive native privacy fixtures
must be on ownership-enforcing PRO-BLADE. The suite never executes a copy.
No application, library source, production install or global loader path changes.
"""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import resource
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

CASES = (
    "initializers", "malformed", "parent-lifetime", "adopt-held",
    "namespace-substitution", "copy-consumer", "compare-independence", "cancel",
    "overlap-root-under-source", "overlap-root-under-target",
    "overlap-source-under-root", "overlap-target-under-root",
    "overlap-root-equals-source", "overlap-root-equals-target",
    "overlap-alias", "overlap-substitution",
    "same-basename", "overlap-cross-engine",
)


def timestamp():
    return datetime.datetime.now(datetime.timezone.utc).isoformat()


def fingerprint(path):
    path = Path(path)
    return {"path": str(path), "resolved": str(path.resolve()),
            "sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
            "mtime_ns": path.stat().st_mtime_ns, "size": path.stat().st_size}


def run(command, env, timeout=30):
    return subprocess.run(command, env=env, text=True, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, timeout=timeout, check=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", default=os.environ.get("CK_CORE_FS_TEST_PREFIX"))
    parser.add_argument("--private-root",
                        default=os.environ.get("DTFILE_PRIVATE_TEST_ROOT", os.environ.get("TMPDIR")))
    parser.add_argument("--keep-evidence", action="store_true",
                        help="keep the build directory and validation.json after a passing run")
    parser.add_argument("--expect-root-header-sha256")
    parser.add_argument("--expect-tree-header-sha256")
    parser.add_argument("--case", action="append", choices=CASES,
                        help="run only the named case(s); omitted means the full suite")
    args = parser.parse_args()
    if not os.environ.get("TMPDIR") or not args.private_root:
        parser.error("explicit TMPDIR and --private-root/DTFILE_PRIVATE_TEST_ROOT are required")
    temporary = Path(os.environ["TMPDIR"]).resolve(strict=True)
    private = Path(args.private_root).resolve(strict=True)
    if sys.platform == "darwin":
        volumes = [p for p in (Path("/Volumes/S8T"), Path("/Volumes/PRO-BLADE")) if p.is_mount()]
        if not any(temporary.is_relative_to(p / "tmp") for p in volumes):
            parser.error("Mac TMPDIR must be below a mounted S8T/tmp or PRO-BLADE/tmp")
        if Path("/Volumes/PRO-BLADE") not in volumes or not private.is_relative_to(Path("/Volumes/PRO-BLADE/tmp")):
            parser.error("Mac positive privacy fixture root must be below mounted PRO-BLADE/tmp")
    if not temporary.is_dir() or not private.is_dir():
        parser.error("temporary and private fixture parents must already exist")

    # A unique task directory holds compiler scratch, executable and evidence.
    build = Path(tempfile.mkdtemp(prefix="sync-journal-root-", dir=temporary))
    env = dict(os.environ, TMPDIR=str(build), TEMP=str(build), TMP=str(build),
               OMP_NUM_THREADS="1", VECLIB_MAXIMUM_THREADS="1")
    # Bound failed assertions without producing unowned core files.
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    pkg = shlex.split(env.get("PKG_CONFIG", "pkg-config"))
    overrides = []
    if args.prefix:
        prefix = Path(args.prefix).resolve(strict=True)
        metadata = [p for p in (prefix / "lib/pkgconfig", prefix / "lib64/pkgconfig") if p.is_dir()]
        if not metadata:
            parser.error("selected prefix has no installed pkg-config directory")
        env["PKG_CONFIG_PATH"] = os.pathsep.join(map(str, metadata))
        env["PKG_CONFIG_LIBDIR"] = env["PKG_CONFIG_PATH"]
        overrides = ["--define-variable=prefix=" + str(prefix)]

    record = {
        "suite": "CDE installed 0.5 journal Root C consumer contracts",
        "status": "INCOMPLETE", "started_utc": timestamp(), "build_directory": str(build),
        "compile_jobs": 1, "case_concurrency": 1,
        "selected_cases": args.case or list(CASES),
        "suite_scope": "focused selection" if args.case else "full suite",
        "duration_baseline": "Prior eight-case installed consumer compile: 0.433 seconds on this Mac; expanded overlap coverage adds C source, not a backend rebuild.",
        "source": fingerprint(Path(__file__).with_name("sync-journal-root.c")),
        "driver": fingerprint(__file__), "cases": [],
        "coverage_limits": [
            "No positive copy/publication or replacement-retention qualification on macOS.",
            "Nonexistent-hint evidence covers mutating acquisition/inventory/cancellation, not journal-write routing; no public direct Root journal-open C API is available.",
            "Compare is tested for independence and is not counted as mutation-Root consumer coverage.",
            "Immediate preparation cancellation races READY; the observed CANCELLED or already-prepared COMPLETE state is recorded, not forced with a fake backend.",
            "Candidate prefix is tested as supplied; success is not a final backend pin qualification.",
            "Static private Root overlap requires exact UNSUPPORTED/ADAPTER/PLAN_TOPOLOGY_UNSAFE and no plan in six ancestry/equality topologies, alias and cross-engine acquisition. Namespace substitution requires typed CHANGED/ADAPTER with METADATA_CHANGED or PLAN_DECISION_STALE and no plan; this stale-Root refusal is not positive overlap detection.",
            "A distinct native directory sharing Root's basename must remain in the plan, including its ordinary child; basename exclusion is not an acceptable identity guard.",
        ],
    }
    report = build / "validation.json"

    def save():
        report.write_text(json.dumps(record, indent=2) + "\n")

    def pkg_query(option):
        command = pkg + overrides + [option, "ck-core-fs-lib"]
        process = run(command, env)
        if process.returncode:
            raise RuntimeError("installed pkg-config query failed: " + process.stdout)
        return process.stdout.strip()

    save()
    try:
        version = pkg_query("--modversion")
        record["pkg_config_version"] = version
        status = run(pkg + overrides + ["--atleast-version=0.5", "ck-core-fs-lib"], env)
        if status.returncode:
            raise RuntimeError("installed library does not advertise API >= 0.5")
        include = Path(pkg_query("--variable=includedir")).resolve(strict=True)
        library_dir = Path(pkg_query("--variable=libdir")).resolve(strict=True)
        root_header = include / "ck_fs_journal_root.h"
        tree_header = include / "ck_fs_tree.h"
        record["headers"] = [fingerprint(p) for p in sorted(include.glob("*.h"))]
        for path, expected in ((root_header, args.expect_root_header_sha256),
                               (tree_header, args.expect_tree_header_sha256)):
            if expected and fingerprint(path)["sha256"] != expected:
                raise RuntimeError("candidate header fingerprint mismatch: " + str(path))
        library = library_dir / ("libck-core-fs-lib.dylib" if sys.platform == "darwin" else "libck-core-fs-lib.so")
        record["shared_library"] = fingerprint(library)
        record["pkg_config_file"] = fingerprint(Path(pkg_query("--variable=pcfiledir")) / "ck-core-fs-lib.pc")
        flags = shlex.split(pkg_query("--cflags"))
        link_flags = shlex.split(pkg_query("--libs"))
        compiler = shlex.split(env.get("CC", "cc"))
        binary = build / "sync-journal-root"
        command = compiler + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-g", "-pthread"]
        command += flags + [record["source"]["path"], "-o", str(binary)] + link_flags
        command += ["-Wl,-rpath," + str(library_dir)]
        record["compile_command"] = command
        record["build_start_utc"] = timestamp()
        start = time.monotonic()
        compile_result = run(command, env, 60)
        record.update(build_end_utc=timestamp(), build_elapsed_seconds=time.monotonic() - start,
                      build_exit=compile_result.returncode)
        (build / "compile.log").write_text(compile_result.stdout)
        if compile_result.returncode:
            raise RuntimeError("C ABI compile/link failed; missing API or compiler error:\n" + compile_result.stdout)
        record["executable"] = fingerprint(binary)
        if record["executable"]["mtime_ns"] < record["source"]["mtime_ns"]:
            raise RuntimeError("executable predates the source input")
        if sys.platform == "darwin":
            linked = run(["otool", "-L", str(binary)], env)
            (build / "linked-libraries.txt").write_text(linked.stdout)
            if linked.returncode or "libck-core-fs-lib.0.5.dylib" not in linked.stdout:
                raise RuntimeError("executable is not linked to the selected 0.5 shared ABI")
        # Compile input and library identities must still match before execution.
        for item in [record["source"], record["driver"], record["shared_library"], *record["headers"]]:
            if fingerprint(item["path"])["sha256"] != item["sha256"]:
                raise RuntimeError("input changed during compilation: " + item["path"])

        owner = Path(tempfile.mkdtemp(prefix="cde-sync-journal-root-", dir=private))
        owner.chmod(0o700)
        ancestor = owner / "private-ancestor"
        ancestor.mkdir(mode=0o700)
        ancestor.chmod(0o700)
        record["private_fixture"] = str(owner)
        record["fixture_uid"] = owner.stat().st_uid
        record["fixture_mode"] = oct(owner.stat().st_mode & 0o7777)
        print("BUILD", binary, "elapsed", record["build_elapsed_seconds"], flush=True)
        save()
        for name in record["selected_cases"]:
            fixture = ancestor / name
            fixture.mkdir(mode=0o700)
            fixture.chmod(0o700)
            start = time.monotonic()
            case = {"name": name, "fixture": str(fixture), "start_utc": timestamp()}
            try:
                process = run([str(binary), name, str(fixture)], env, 40)
                case.update(exit=process.returncode, output=process.stdout,
                            status="PASS" if process.returncode == 0 else "FAIL")
                results = [json.loads(line[7:]) for line in process.stdout.splitlines() if line.startswith("RESULT ")]
                if process.returncode == 0 and len(results) != 1:
                    case["status"] = "FAIL"
                    case["protocol_error"] = "missing or duplicate explicit case result"
                case["asserted_results"] = results
                if sys.platform == "darwin":
                    images = [Path(line[8:]).resolve() for line in process.stdout.splitlines() if line.startswith("LIBRARY ")]
                    case["loaded_library_paths"] = list(map(str, images))
                    if not images or images != [Path(record["shared_library"]["resolved"])]:
                        case["status"] = "FAIL"
                        case["loader_error"] = "runtime image does not match chosen installed shared library"
            except subprocess.TimeoutExpired as error:
                case.update(exit="timeout", status="FAIL", output=str(error.stdout or ""))
            case.update(end_utc=timestamp(), elapsed_seconds=time.monotonic() - start)
            record["cases"].append(case)
            (build / (name + ".log")).write_text(case["output"])
            print(name, case["status"], case["output"].strip(), flush=True)
            save()
        for item in [record["source"], record["driver"], record["shared_library"], *record["headers"]]:
            if fingerprint(item["path"])["sha256"] != item["sha256"]:
                raise RuntimeError("input changed during qualification: " + item["path"])
        record["status"] = "PASS" if all(c["status"] == "PASS" for c in record["cases"]) else "FAIL"
        if record["status"] == "PASS":
            shutil.rmtree(owner)
            record["fixture_cleanup"] = "Removed only this suite's private fixture after all worker drains and passing cases."
        else:
            record["fixture_cleanup"] = "Failed-case fixture retained for diagnosis; no failure is converted to a skip."
    except Exception as error:
        record["status"] = "FAIL"
        record["error"] = str(error)
        print(str(error), file=sys.stderr, flush=True)
    record["finished_utc"] = timestamp()
    save()
    if record["status"] == "PASS" and not args.keep_evidence:
        shutil.rmtree(build)
        print("VALIDATION_RECORD removed after a passing run (use --keep-evidence)", flush=True)
    else:
        print("VALIDATION_RECORD", report, flush=True)
    return 0 if record["status"] == "PASS" else 1


if __name__ == "__main__":
    raise SystemExit(main())
