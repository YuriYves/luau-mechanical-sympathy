"""Follow Roblox Studio's Luau version: the steps the update workflow (.github/workflows/luau-update.yml) runs.

  python release.py plan     pick the Luau tag to build: the one Studio runs, once luau-lang/luau has tagged it.
                             Prints KEY=VALUE lines (current, studio, target, bump); writes them to
                             $GITHUB_OUTPUT when it is set.
  python release.py bump T   move LUAU_TAG in ../lms/build.sh to T
  python release.py version  raise the last number of lms's version, so that merging publishes a release
  python release.py flags [--keep]
                             after ../lms/update_flags.sh: keep the old flags.json if no value changed, so a new
                             read date alone opens no pull request (--keep: always take the new one, after a bump)
  python release.py report OLD
                             after building: what changed since Luau OLD (opcodes, builtins, flags), whether the
                             model prices every opcode, the solution tests and the validation suites. Writes the
                             pull request body to report.md and needs_calibration=true|false to $GITHUB_OUTPUT.

Studio's version is read from Roblox's public client-version endpoint. Its 0.NNN matches Luau's tag 0.NNN, and
Studio usually ships it a few days before the tag exists, so plan waits for the tag.
"""
import json, os, re, subprocess, sys, urllib.request

import common

BUILD_SH = os.path.join(common.LMS_DIR, "build.sh")
FLAGS_JSON = os.path.join(common.LMS_DIR, "data", "flags.json")
STUDIO_VERSION_URL = "https://clientsettingscdn.roblox.com/v2/client-version/WindowsStudio64"
LUAU_REPO = "https://github.com/luau-lang/luau"
RAW_BYTECODE_H = "https://raw.githubusercontent.com/luau-lang/luau/{tag}/Common/include/Luau/Bytecode.h"


def output(**values):
	for k, v in values.items():
		print(f"{k}={v}")
	if os.environ.get("GITHUB_OUTPUT"):
		with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as f:
			for k, v in values.items():
				f.write(f"{k}={v}\n")


def minor(tag):
	m = re.fullmatch(r"0\.(\d+)", tag)
	return int(m.group(1)) if m else -1


def current_tag():
	return re.search(r'^LUAU_TAG="([^"]+)"', open(BUILD_SH, encoding="utf-8").read(), re.M).group(1)


def fetch(url):
	with urllib.request.urlopen(url, timeout=30) as r:
		return r.read().decode("utf-8")


def plan():
	current = current_tag()
	studio_version = json.loads(fetch(STUDIO_VERSION_URL))["version"]  # "0.750.0.7502041"
	studio = ".".join(studio_version.split(".")[:2])
	tags = set(re.findall(r"refs/tags/(0\.\d+)$",
		subprocess.run(["git", "ls-remote", "--tags", LUAU_REPO], capture_output=True,
		text=True, check=True).stdout, re.M))
	target = studio if studio in tags and minor(studio) > minor(current) else current
	output(current=current, studio=studio, studio_version=studio_version, target=target,
		bump=str(target != current).lower())


def bump(tag):
	text = open(BUILD_SH, encoding="utf-8").read()
	open(BUILD_SH, "w", encoding="utf-8", newline="\n").write(
		re.sub(r'^LUAU_TAG="[^"]+"', f'LUAU_TAG="{tag}"', text, count=1, flags=re.M))


def next_version():
	cmake, plugin = os.path.join(common.LMS_DIR, "CMakeLists.txt"), os.path.join(git_root(), ".claude-plugin", "plugin.json")
	old = re.search(r"project\(lms VERSION ([\d.]+)", open(cmake, encoding="utf-8").read()).group(1)
	major, middle, last = old.split(".")
	new = f"{major}.{middle}.{int(last) + 1}"
	for path, before, after in ((cmake, f"VERSION {old}", f"VERSION {new}"), (plugin, f"/v{old}/", f"/v{new}/"),
		(plugin, f'"version": "{old}"', f'"version": "{new}"')):
		text = open(path, encoding="utf-8").read()
		assert text.count(before) == 1, path
		open(path, "w", encoding="utf-8", newline="\n").write(text.replace(before, after))
	output(version=new)


def flag_values(text):
	return {k: v["value"] for k, v in json.loads(text)["flags"].items()}


def flags(keep):
	old = subprocess.run(["git", "show", f"HEAD:{os.path.relpath(FLAGS_JSON, git_root()).replace(os.sep, '/')}"],
		capture_output=True, text=True, cwd=git_root(), check=True).stdout
	new = open(FLAGS_JSON, encoding="utf-8").read()
	changed = flag_values(old) != flag_values(new)
	if not changed and not keep:
		open(FLAGS_JSON, "w", encoding="utf-8", newline="").write(old)
	output(flags_changed=str(changed).lower())


def git_root():
	return subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True,
		cwd=common.HERE, check=True).stdout.strip()


def enum_names(text, enum, prefix):
	body = text[text.index(f"enum {enum}"):]
	body = re.sub(r"//[^\n]*", "", body[:body.index("};")])
	return [n for n in re.findall(prefix + r"([A-Z0-9_]+)", body) if not n.startswith("_")]


def builtin_ids(text):
	body = text[text.index("enum LuauBuiltinFunction"):]
	body = re.sub(r"//[^\n]*", "", body[:body.index("};")])
	ids, nxt = {}, 0
	for name, value in re.findall(r"LBF_([A-Z0-9_]+)\s*(?:=\s*(\d+))?", body):
		nxt = int(value) if value else nxt
		ids[name] = nxt
		nxt += 1
	return ids


def report(old_tag):
	new_tag = current_tag()
	new_h = open(os.path.join(common.LUAU_SRC, "Common", "include", "Luau", "Bytecode.h"), encoding="utf-8").read()
	old_h = fetch(RAW_BYTECODE_H.format(tag=old_tag)) if old_tag != new_tag else new_h
	lines, reasons = [], []

	old_ops, new_ops = enum_names(old_h, "LuauOpcode", "LOP_"), enum_names(new_h, "LuauOpcode", "LOP_")
	added, removed = [o for o in new_ops if o not in old_ops], [o for o in old_ops if o not in new_ops]
	model = json.load(open(common.MODEL_JSON))
	priced = {k.split("[")[0].split("#")[0] for k in model["ops"]} | {"CALLFB"}  # CALLFB runs as CALL
	unpriced = [o for o in new_ops if o not in priced]
	lines.append(f"## Luau {old_tag} -> {new_tag}\n")
	lines.append(f"- Opcodes added: {', '.join(added) or 'none'}; removed: {', '.join(removed) or 'none'}")
	lines.append(f"- Opcodes the model has no cost for (lms gives them a generic one): {', '.join(unpriced) or 'none'}")
	if added:
		reasons.append("new opcodes: " + ", ".join(added))

	old_b, new_b = builtin_ids(old_h), builtin_ids(new_h)
	moved = [f"{n} {old_b[n]}->{i}" for n, i in new_b.items() if n in old_b and old_b[n] != i]
	lines.append(f"- Builtins added: {', '.join(n for n in new_b if n not in old_b) or 'none'}; "
		f"removed: {', '.join(n for n in old_b if n not in new_b) or 'none'}; "
		f"renumbered (priced by name, so harmless): {', '.join(moved) or 'none'}")

	lms = subprocess.run([common.LMS, "flags"], capture_output=True, text=True).stdout
	unread = [l.split()[0] for l in lms.splitlines()[4:] if l.split()[2:3] == ["-"]]
	lines.append(f"- Luau flags lms is built with that neither Studio nor the endpoint reported (left at the "
		f"open-source default): {', '.join(unread) or 'none'}")

	solutions = subprocess.run([common.LMS, "solutions", "check"], capture_output=True, text=True)
	last = (solutions.stdout.strip().splitlines() or ["(no output)"])[-1]
	lines.append(f"\n## Checks\n\n- `lms solutions check`: {last}")
	if solutions.returncode:
		reasons.append("solution tests fail")

	import validate
	baseline = json.load(open(common.data("baseline.json")))
	for suite, got in validate.main([]).items():
		(ok, n), (bok, bn) = got["order"], baseline[suite]["order"]
		lines.append(f"- {suite} suite: order {ok}/{n} (calibrated model {bok}/{bn}), median error "
			f"{got['median_error']}% (was {baseline[suite]['median_error']}%)")
		if ok / max(n, 1) < bok / max(bn, 1):
			reasons.append(f"{suite} suite orders fewer pairs right")

	needs = bool(reasons)
	lines.insert(0, "Opened by the Luau update workflow. The model stays calibrated on its old Luau version and is "
		"marked provisional: lms warns that absolute times are approximate.\n")
	lines.append("\n## Verdict\n")
	lines.append(("Needs a Studio calibration (tools/calibration/README.md): " + "; ".join(reasons)) if needs else
		"Nothing points to a cost change. Review the diff and merge; rescale from the anchors "
		"(lms anchors studio, then lms anchors fit) when convenient.")
	open("report.md", "w", encoding="utf-8").write("\n".join(lines) + "\n")
	print("\n".join(lines))
	output(needs_calibration=str(needs).lower())


if __name__ == "__main__":
	cmd = sys.argv[1] if len(sys.argv) > 1 else ""
	if cmd == "plan":
		plan()
	elif cmd == "bump" and len(sys.argv) > 2:
		bump(sys.argv[2])
	elif cmd == "version":
		next_version()
	elif cmd == "flags":
		flags("--keep" in sys.argv)
	elif cmd == "report" and len(sys.argv) > 2:
		report(sys.argv[2])
	else:
		sys.exit(__doc__)
