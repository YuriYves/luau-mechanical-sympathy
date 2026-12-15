"""Paths and helpers shared by the calibration scripts."""
import json, os, re, subprocess, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.dirname(HERE)
LMS_DIR = os.path.join(TOOLS, "lms")
LMS = os.path.join(LMS_DIR, "build", "lms.exe" if os.name == "nt" else "lms")
MODEL_JSON = os.path.join(LMS_DIR, "data", "model.json")
COSTS_MD = os.path.join(TOOLS, "..", "references", "costs.md")
LUAU_SRC = os.environ.get("LUAU_SRC", os.path.join(LMS_DIR, ".luau"))


def data(*parts):
    return os.path.join(HERE, "data", *parts)


def lms_json(args, source):
    """Runs `lms ARGS FILE --json` on a temporary file holding SOURCE and returns the parsed output."""
    if not os.path.exists(LMS):
        raise SystemExit(f"{LMS} not found: build lms first (tools/lms/build.sh)")
    fd, path = tempfile.mkstemp(suffix=".luau")
    os.write(fd, source.encode("utf-8"))
    os.close(fd)
    try:
        # --reference: predict the calibration machine even when `lms build` saved a local profile here
        extra = [] if args[0] == "trace" else ["--json", "--reference"]
        r = subprocess.run([LMS, args[0], path, *args[1:], *extra], capture_output=True, text=True)
        if r.returncode:
            raise RuntimeError(r.stderr)
        return json.loads(r.stdout)
    finally:
        os.unlink(path)


def read_results(files):
    """Studio results ("name=ns;name=ns...", lines starting with # ignored): the minimum of each name."""
    best = {}
    for f in files:
        for line in open(f, encoding="utf-8"):
            if line.startswith("#"):
                continue
            for item in line.strip().split(";"):
                if "=" not in item:
                    continue
                k, v = item.rsplit("=", 1)
                try:
                    best[k] = min(best.get(k, float("inf")), float(v))
                except ValueError:
                    pass
    return best


def builtin_names():
    """Luau builtin function names by id ("MATH_ABS"), read from the Luau checkout lms is built with; None for
    ids the enum skips (reserved ranges)."""
    path = os.path.join(LUAU_SRC, "Common", "include", "Luau", "Bytecode.h")
    text = open(path, encoding="utf-8").read()
    body = text[text.index("enum LuauBuiltinFunction"):]
    body = re.sub(r"//[^\n]*", "", body[:body.index("};")])
    names, nxt = [], 0
    for name, value in re.findall(r"LBF_([A-Z0-9_]+)\s*(?:=\s*(\d+))?", body):
        nxt = int(value) if value else nxt
        names += [None] * (nxt - len(names))
        names.append(name)
        nxt += 1
    return names
