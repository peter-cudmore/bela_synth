#!/usr/bin/env -S uv run --script
from __future__ import annotations

import argparse
import shutil
import string
import subprocess
import sys
from pathlib import Path
from typing import Sequence

APP_NAME = "bass_synth"
RUST_SERVER_NAME = "bass_synth_ui"
RUST_SERVER_TARGET = "armv7-unknown-linux-gnueabihf"
DISPLAY_TOUCH_TESTER_NAME = "display_touch_tester"
OVERLAY_NAME = "BBB-ST7796S-FT6336U-00A0"
STACK_SERVICE_NAME = "bass_synth_stack.service"
BELA_USER = "root"
REMOTE_ROOT = "/root/bass_synth"
REMOTE_WEBAPP_PATH = f"{REMOTE_ROOT}/webapp"
REMOTE_START_SCRIPT_PATH = f"{REMOTE_ROOT}/start_bass_synth_stack.sh"
REMOTE_SERVICE_PATH = f"/etc/systemd/system/{STACK_SERVICE_NAME}"
REMOTE_OVERLAY_PATH = f"/lib/firmware/{OVERLAY_NAME}.dtbo"


class DeployError(RuntimeError):
    pass


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Build and deploy bass_synth and related artifacts to Bela.",
    )
    parser.add_argument("--bela-host", default="bela.local")
    return parser.parse_args()


def assert_command(name: str) -> None:
    if shutil.which(name) is None:
        raise DeployError(f"error: required command '{name}' was not found in PATH")


def run_native(
    file_path: str,
    arguments: Sequence[str] = (),
    *,
    cwd: Path | None = None,
    capture_output: bool = False,
) -> str | None:
    executable = shutil.which(file_path) or file_path
    completed = subprocess.run(
        [executable, *arguments],
        cwd=str(cwd) if cwd is not None else None,
        check=False,
        text=True,
        capture_output=capture_output,
    )
    if completed.returncode != 0:
        argument_text = " ".join(arguments)
        suffix = f" {argument_text}" if argument_text else ""
        raise DeployError(f"error: command failed: {file_path}{suffix}")
    if capture_output:
        return completed.stdout.strip()
    return None


def run_wsl(command: str, *, as_root: bool = False, capture_output: bool = False) -> str | None:
    arguments = []
    if as_root:
        arguments.extend(["-u", "root"])
    arguments.extend(["bash", "-lc", command])
    return run_native("wsl.exe", arguments, capture_output=capture_output)


def test_wsl_bela_mount() -> bool:
    completed = subprocess.run(
        ["wsl.exe", "bash", "-lc", "[ -d /mnt/bela/root/Bela ] && [ -d /mnt/bela/usr ]"],
        check=False,
        text=True,
        capture_output=True,
    )
    return completed.returncode == 0


def get_bela_drive_candidates() -> list[str]:
    candidates: list[str] = []
    for letter in string.ascii_uppercase:
        drive_root = Path(f"{letter}:/")
        if not drive_root.exists():
            continue
        if (drive_root / "root" / "Bela").is_dir() and (drive_root / "usr").is_dir():
            candidates.append(f"{letter}:")
    return candidates


def ensure_bela_mount() -> None:
    print("Checking Bela sysroot mount in WSL...", flush=True)
    if test_wsl_bela_mount():
        return

    candidates = get_bela_drive_candidates()
    if not candidates:
        raise DeployError(
            "error: Bela is not mounted at /mnt/bela and no Windows drive containing root\\Bela was found."
        )

    checked_drives: list[str] = []
    for drive_spec in candidates:
        checked_drives.append(drive_spec)
        print(f"Attempting to mount {drive_spec} at /mnt/bela...", flush=True)
        mount_command = "\n".join(
            [
                "mkdir -p /mnt/bela",
                "if mountpoint -q /mnt/bela; then",
                "  umount /mnt/bela",
                "fi",
                f"mount -t drvfs '{drive_spec}' /mnt/bela",
            ]
        )
        try:
            run_wsl(mount_command, as_root=True)
        except DeployError as exc:
            print(str(exc), file=sys.stderr, flush=True)
            continue
        if test_wsl_bela_mount():
            return

    checked = ", ".join(checked_drives)
    raise DeployError(
        "error: Bela is not mounted at /mnt/bela and automatic mount failed. "
        f"Checked Windows drives: {checked}"
    )


def get_wsl_path(path: Path) -> str:
    resolved = path.resolve()
    command = f"wslpath -a {shell_quote(str(resolved))}"
    output = run_wsl(command, capture_output=True)
    assert output is not None
    return output


def shell_quote(value: str) -> str:
    return "'" + value.replace("'", "'\"'\"'") + "'"


def require_file(path: Path, description: str) -> None:
    if not path.is_file():
        raise DeployError(f"error: expected {description} at {path}")


def require_dir(path: Path, description: str) -> None:
    if not path.is_dir():
        raise DeployError(f"error: expected {description} at {path}")


def build_app(root_dir_wsl: str, build_dir: Path, app_path: Path) -> None:
    ensure_bela_mount()
    cache_path = build_dir / "CMakeCache.txt"
    escaped_root_dir_wsl = shell_quote(root_dir_wsl)

    if not cache_path.is_file():
        print(f"Configuring {APP_NAME}...", flush=True)
        run_wsl(
            " && ".join(
                [
                    f"cd {escaped_root_dir_wsl}",
                    "cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_TOOLCHAIN_FILE=cmake/bela-toolchain.cmake",
                ]
            )
        )

    print(f"Building {APP_NAME}...", flush=True)
    run_wsl(f"cd {escaped_root_dir_wsl} && cmake --build build -j 4")
    require_file(app_path, "built binary")


def build_rust_binary(crate_dir: Path, binary_name: str, output_path: Path, *, clean_target: bool = False) -> None:
    ensure_bela_mount()
    crate_dir_wsl = get_wsl_path(crate_dir)
    escaped_crate_dir_wsl = shell_quote(crate_dir_wsl)
    escaped_target = shell_quote(RUST_SERVER_TARGET)
    commands = [
        "set -euo pipefail",
        f"cd {escaped_crate_dir_wsl}",
        "command -v cargo >/dev/null || { echo 'error: cargo was not found in WSL PATH'; exit 1; }",
        "command -v rustup >/dev/null || { echo 'error: rustup was not found in WSL PATH'; exit 1; }",
        f"rustup target list --installed | grep -Fqx {escaped_target} || {{ echo 'error: rust target {RUST_SERVER_TARGET} is not installed in WSL'; exit 1; }}",
        "[ -x /usr/local/linaro/arm-bela-linux-gnueabihf/bin/arm-linux-gnueabihf-gcc ] || {",
        "  echo 'error: Bela ARM linker /usr/local/linaro/arm-bela-linux-gnueabihf/bin/arm-linux-gnueabihf-gcc was not found in WSL'",
        "  exit 1",
        "}",
    ]
    if clean_target:
        commands.append(f"cargo clean --target {escaped_target}")
    commands.append(f"cargo build --release --target {escaped_target}")

    print(f"Building {binary_name}...", flush=True)
    run_wsl("\n".join(commands))
    require_file(output_path, "built Rust binary")


def build_overlay(root_dir_wsl: str, overlay_source_path: Path, overlay_output_path: Path) -> None:
    overlay_source_wsl = get_wsl_path(overlay_source_path)
    escaped_root_dir_wsl = shell_quote(root_dir_wsl)
    escaped_overlay_source_wsl = shell_quote(overlay_source_wsl)
    overlay_build_command = "\n".join(
        [
            "set -euo pipefail",
            "command -v dtc >/dev/null || { echo 'error: dtc was not found in WSL PATH'; exit 1; }",
            f"mkdir -p {escaped_root_dir_wsl}/build/overlays",
            f"dtc -@ -I dts -O dtb -o {escaped_root_dir_wsl}/build/overlays/{OVERLAY_NAME}.dtbo {escaped_overlay_source_wsl}",
        ]
    )

    print("Compiling overlay...", flush=True)
    run_wsl(overlay_build_command)
    require_file(overlay_output_path, "built overlay")


def build_webapp(webapp_dir: Path, webapp_dist_dir: Path) -> None:
    print("Building webapp...", flush=True)
    run_native("npx", ["pnpm", "run", "build"], cwd=webapp_dir)
    require_dir(webapp_dist_dir, "webapp build output")


def ssh_command(bela_host: str, remote_command: str) -> None:
    run_native("ssh", [f"{BELA_USER}@{bela_host}", remote_command])


def disable_live_service(bela_host: str) -> None:
    print(f"Disabling live service on {BELA_USER}@{bela_host}...", flush=True)
    ssh_command(
        bela_host,
        (
            f"if [ -f '{REMOTE_SERVICE_PATH}' ] || "
            f"systemctl list-unit-files '{STACK_SERVICE_NAME}' --no-legend | awk 'NF {{ found=1 }} END {{ exit(found ? 0 : 1) }}'; "
            f"then systemctl disable --now '{STACK_SERVICE_NAME}'; fi"
        ),
    )


def deploy_binary(local_path: Path, remote_path: str, description: str, bela_host: str) -> None:
    local_path_for_scp = local_path.resolve().as_posix()
    print(f"Deploying {description} to {BELA_USER}@{bela_host}:{REMOTE_ROOT}/...", flush=True)
    ssh_command(bela_host, f"mkdir -p {REMOTE_ROOT}")
    run_native("scp", [local_path_for_scp, f"{BELA_USER}@{bela_host}:{remote_path}.new"])
    ssh_command(bela_host, f"chmod +x {remote_path}.new && mv {remote_path}.new {remote_path}")


def deploy_webapp(webapp_dist_dir: Path, bela_host: str) -> None:
    dist_source = f"{webapp_dist_dir.resolve().as_posix()}/."
    print(f"Deploying webapp to {BELA_USER}@{bela_host}:{REMOTE_WEBAPP_PATH}/...", flush=True)
    ssh_command(bela_host, f"rm -rf {REMOTE_WEBAPP_PATH} && mkdir -p {REMOTE_WEBAPP_PATH}")
    run_native("scp", ["-r", dist_source, f"{BELA_USER}@{bela_host}:{REMOTE_WEBAPP_PATH}/"])


def deploy_overlay(overlay_output_path: Path, bela_host: str) -> None:
    overlay_path_for_scp = overlay_output_path.resolve().as_posix()
    print(f"Deploying overlay to {BELA_USER}@{bela_host}:{REMOTE_OVERLAY_PATH}...", flush=True)
    run_native("scp", [overlay_path_for_scp, f"{BELA_USER}@{bela_host}:{REMOTE_OVERLAY_PATH}.new"])
    ssh_command(bela_host, f"mv {REMOTE_OVERLAY_PATH}.new {REMOTE_OVERLAY_PATH}")


def deploy_stack_runtime(start_script_path: Path, service_path: Path, bela_host: str) -> None:
    print("Deploying startup script and systemd unit...", flush=True)
    run_native("scp", [start_script_path.resolve().as_posix(), f"{BELA_USER}@{bela_host}:{REMOTE_START_SCRIPT_PATH}"])
    run_native("scp", [service_path.resolve().as_posix(), f"{BELA_USER}@{bela_host}:{REMOTE_SERVICE_PATH}"])
    ssh_command(bela_host, f"chmod +x {REMOTE_START_SCRIPT_PATH} && systemctl daemon-reload")


def enable_live_service(bela_host: str) -> None:
    print(f"Re-enabling live service on {BELA_USER}@{bela_host}...", flush=True)
    ssh_command(bela_host, f"systemctl enable --now '{STACK_SERVICE_NAME}' && systemctl is-active '{STACK_SERVICE_NAME}'")


def main() -> int:
    args = parse_args()
    root_dir = Path(__file__).resolve().parent
    webapp_dir = root_dir / "webapp" / "packages" / "webapp"
    build_dir = root_dir / "build"
    app_path = build_dir / APP_NAME
    rust_server_manifest = root_dir / "bass_synth_ui" / "Cargo.toml"
    rust_server_path = root_dir / "bass_synth_ui" / "target" / RUST_SERVER_TARGET / "release" / RUST_SERVER_NAME
    display_touch_tester_manifest = root_dir / "tools" / "display_touch_tester" / "Cargo.toml"
    display_touch_tester_path = root_dir / "tools" / "display_touch_tester" / "target" / RUST_SERVER_TARGET / "release" / DISPLAY_TOUCH_TESTER_NAME
    stack_start_script_path = root_dir / "tools" / "start_bass_synth_stack.sh"
    stack_service_path = root_dir / "tools" / "bass_synth_stack.service"
    webapp_dist_dir = webapp_dir / "dist"
    overlay_source_path = root_dir / "control_board" / "overlays" / f"{OVERLAY_NAME}.dts"
    overlay_output_path = build_dir / "overlays" / f"{OVERLAY_NAME}.dtbo"

    for command in ("wsl.exe", "npx", "ssh", "scp"):
        assert_command(command)

    require_file(rust_server_manifest, "Rust manifest")
    require_file(display_touch_tester_manifest, "display touch tester manifest")
    require_file(stack_start_script_path, "startup script")
    require_file(stack_service_path, "systemd unit")
    require_file(overlay_source_path, "overlay source")

    root_dir_wsl = get_wsl_path(root_dir)

    build_app(root_dir_wsl, build_dir, app_path)
    build_rust_binary(rust_server_manifest.parent, RUST_SERVER_NAME, rust_server_path)
    build_rust_binary(
        display_touch_tester_manifest.parent,
        DISPLAY_TOUCH_TESTER_NAME,
        display_touch_tester_path,
        clean_target=True,
    )
    build_overlay(root_dir_wsl, overlay_source_path, overlay_output_path)
    build_webapp(webapp_dir, webapp_dist_dir)
    disable_live_service(args.bela_host)
    deploy_binary(app_path, f"{REMOTE_ROOT}/{APP_NAME}", APP_NAME, args.bela_host)
    deploy_binary(rust_server_path, f"{REMOTE_ROOT}/{RUST_SERVER_NAME}", RUST_SERVER_NAME, args.bela_host)
    deploy_stack_runtime(stack_start_script_path, stack_service_path, args.bela_host)
    deploy_binary(
        display_touch_tester_path,
        f"{REMOTE_ROOT}/{DISPLAY_TOUCH_TESTER_NAME}",
        DISPLAY_TOUCH_TESTER_NAME,
        args.bela_host,
    )
    deploy_overlay(overlay_output_path, args.bela_host)
    deploy_webapp(webapp_dist_dir, args.bela_host)
    enable_live_service(args.bela_host)

    print(
        f"Done. Deployed {APP_NAME}, {RUST_SERVER_NAME}, {DISPLAY_TOUCH_TESTER_NAME}, "
        f"the startup stack, the webapp, and the overlay to {args.bela_host}.",
        flush=True,
    )
    print(f"Webapp available at http://{args.bela_host}/", flush=True)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except DeployError as exc:
        print(str(exc), file=sys.stderr, flush=True)
        raise SystemExit(1)
