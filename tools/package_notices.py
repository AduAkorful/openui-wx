"""Install license texts and a dependency inventory for the Linux archive."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess


def output(*command):
    return subprocess.check_output(command, text=True, encoding="utf-8")


def rust_notices(rustc, destination):
    docs = Path(output(rustc, "--print", "sysroot").strip()) / "share/doc/rust"
    destination.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(docs / "COPYRIGHT-library.html", destination / "COPYRIGHT-library.html")
    shutil.copytree(docs / "licenses", destination / "licenses", dirs_exist_ok=True)
    return output(rustc, "--version", "--verbose")


def cargo_notices(cargo, manifest, target, destination):
    metadata = json.loads(output(
        cargo, "metadata", "--locked", "--offline", "--filter-platform", target,
        "--format-version", "1", "--manifest-path", manifest,
    ))
    inventory = []
    for package in sorted(metadata["packages"], key=lambda pkg: (pkg["name"], pkg["version"])):
        if package["id"] == metadata["resolve"]["root"]:
            continue
        directory = Path(package["manifest_path"]).parent
        files = {path for path in directory.iterdir()
                 if path.is_file() and path.name.upper().startswith(("LICENSE", "LICENCE", "UNLICENSE",
                                                                    "COPYING", "NOTICE"))}
        if package["license_file"]:
            files.add(directory / package["license_file"])
        if not files:
            raise RuntimeError(f"Missing license text for {package['name']} {package['version']}.")
        name = f"{package['name']}-{package['version']}"
        notices = destination / "cargo" / name
        notices.mkdir(parents=True, exist_ok=True)
        for path in sorted(files):
            shutil.copyfile(path, notices / path.name)
        inventory.append({
            "name": package["name"],
            "version": package["version"],
            "license": package["license"],
            "source": package["source"],
            "notice_files": [f"cargo/{name}/{path.name}" for path in sorted(files)],
        })
    return inventory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cargo", required=True)
    parser.add_argument("--rustc", required=True)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()

    compiler = rust_notices(args.rustc, args.output / "rust")
    target = next(line.removeprefix("host: ") for line in compiler.splitlines() if line.startswith("host: "))
    crates = cargo_notices(args.cargo, args.manifest, target, args.output)
    shutil.copyfile(args.manifest.with_name("Cargo.lock"), args.output / "Cargo.lock")
    manifest = {"rustc": compiler.splitlines()[0], "target": target, "packages": crates}
    (args.output / "rust-dependencies.json").write_text(
        json.dumps(manifest, indent=2) + "\n", encoding="utf-8"
    )


if __name__ == "__main__":
    main()
