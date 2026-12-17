"""Packs the skill with lms already built, for people without a compiler. The lms workflow runs it for each release.

  python package.py version         the version in CMakeLists.txt; fails when the plugin has another one
  python package.py pack BIN OUT    BIN holds lms.exe (Windows), lms-linux and lms-macos, as many as there are.
                                    Writes to OUT:
                                      luau-mechanical-sympathy.mcpb        the MCP server for every system in BIN
                                      luau-mechanical-sympathy-SYSTEM.zip  the skill's folder, ready for a skills folder

Each package holds the whole skill, since lms reads the solutions and the references from the folder it is in.
"""
import json, os, re, subprocess, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
SKILL = os.path.dirname(os.path.dirname(HERE))
REPO = os.path.dirname(os.path.dirname(SKILL))
NAME = "luau-mechanical-sympathy"
URL = f"https://github.com/YuriYves/{NAME}"
# File in BIN -> (system in the zip's name, platform in the bundle).
BINARIES = {"lms.exe": ("windows-x64", "win32"), "lms-linux": ("linux-x64", "linux"), "lms-macos": ("macos", "darwin")}


def read(*path):
	with open(os.path.join(*path), "rb") as f:
		return f.read()


def version():
	found = re.search(r"project\(lms VERSION ([\d.]+)", read(HERE, "CMakeLists.txt").decode()).group(1)
	plugin = json.loads(read(REPO, ".claude-plugin", "plugin.json"))
	if plugin["mcpServers"] != f"{URL}/releases/download/v{found}/{NAME}.mcpb":
		sys.exit(f"lms is {found}, but .claude-plugin/plugin.json points at {plugin['mcpServers']}")
	if plugin.get("version") != found:
		sys.exit(f"lms is {found}, but the version in .claude-plugin/plugin.json is {plugin.get('version')}")
	return found


def skill_files():
	"""Path in the skill's folder -> contents, for every file git tracks, plus the licenses."""
	names = subprocess.run(["git", "ls-files", "-z", "."], cwd=SKILL, capture_output=True, check=True).stdout.decode().split("\0")
	files = {name: read(SKILL, name) for name in names if name}
	files["LICENSE"] = read(REPO, "LICENSE")
	luau = os.environ.get("LUAU_SRC") or os.path.join(HERE, ".luau")
	files["tools/lms/build/LICENSE-luau.txt"] = read(luau, "LICENSE.txt") + b"\n\n" + read(luau, "lua_LICENSE.txt")
	return files


def manifest(platforms):
	lms = "${__dirname}/skill/tools/lms/build/"
	commands = {platform: lms + name for name, (_, platform) in BINARIES.items() if platform in platforms}
	default = commands.get("linux") or next(iter(commands.values()))
	return {
		"manifest_version": "0.3",
		"name": "lms",
		"display_name": "Luau Mechanical Sympathy",
		"version": version(),
		"description": "Know what each line of Luau costs in Roblox, compare versions, and find tested solutions",
		"author": {"name": "YuriYves", "url": "https://github.com/YuriYves"},
		"repository": {"type": "git", "url": URL + ".git"},
		"license": "MIT",
		"keywords": ["roblox", "luau", "performance"],
		"server": {
			"type": "binary",
			"entry_point": default.replace("${__dirname}/", ""),
			"mcp_config": {
				"command": default,
				"args": ["mcp"],
				"platform_overrides": {platform: {"command": command, "args": ["mcp"]} for platform, command in commands.items()},
			},
		},
		"tools_generated": True,
		"prompts_generated": True,
		"compatibility": {"platforms": sorted(platforms)},
	}


def write(path, files):
	with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
		for name, data in sorted(files.items()):
			entry = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
			entry.create_system = 3  # Unix, so that the mode below counts
			runs = os.path.basename(name) in (*BINARIES, "lms") or name.endswith(".sh")
			entry.external_attr = (0o100755 if runs else 0o100644) << 16
			entry.compress_type = zipfile.ZIP_DEFLATED
			z.writestr(entry, data)
	print(f"{path}: {len(files)} files, {os.path.getsize(path) / 1e6:.1f} MB")


def pack(bin_dir, out):
	os.makedirs(out, exist_ok=True)
	skill = skill_files()
	found = {name: read(bin_dir, name) for name in BINARIES if os.path.isfile(os.path.join(bin_dir, name))}
	if not found:
		sys.exit(f"no {', '.join(BINARIES)} in {bin_dir}")
	for name, data in found.items():
		built = "tools/lms/build/lms" + (".exe" if name.endswith(".exe") else "")
		write(os.path.join(out, f"{NAME}-{BINARIES[name][0]}.zip"), {f"{NAME}/{k}": v for k, v in {**skill, built: data}.items()})
	bundle = {f"skill/{k}": v for k, v in {**skill, **{"tools/lms/build/" + name: data for name, data in found.items()}}.items()}
	bundle["manifest.json"] = json.dumps(manifest({BINARIES[name][1] for name in found}), indent=2).encode()
	write(os.path.join(out, f"{NAME}.mcpb"), bundle)


if __name__ == "__main__":
	if sys.argv[1:] == ["version"]:
		print(version())
	elif len(sys.argv) == 4 and sys.argv[1] == "pack":
		pack(*sys.argv[2:])
	else:
		sys.exit(__doc__)
