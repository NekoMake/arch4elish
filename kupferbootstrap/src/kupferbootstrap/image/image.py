import atexit
import gzip
import logging
import os
import shlex
import shutil
import subprocess
import tempfile
import click
from signal import pause
from subprocess import CompletedProcess
from typing import Optional, Union

from kupferbootstrap.config.state import config, Profile
from kupferbootstrap.chroot.device import DeviceChroot, get_device_chroot
from kupferbootstrap.constants import (
    Arch,
    BASE_LOCAL_PACKAGES,
    BASE_PACKAGES,
    POST_INSTALL_CMDS,
)
from kupferbootstrap.distro.distro import get_base_distro, get_kupfer_https
from kupferbootstrap.devices.device import Device, get_profile_device
from kupferbootstrap.exec.cmd import run_cmd, run_root_cmd
from kupferbootstrap.exec.file import (
    get_temp_dir,
    root_write_file,
    root_makedir,
    makedir,
)
from kupferbootstrap.flavours.flavour import Flavour, get_profile_flavour
from kupferbootstrap.net.ssh import copy_ssh_keys
from kupferbootstrap.packages.build import (
    build_enable_qemu_binfmt,
    build_packages,
    filter_pkgbuilds,
)
from kupferbootstrap.version.cli import _check_kbs_version
from kupferbootstrap.wrapper import enforce_wrap

from .uefi import (
    ESP_DEFAULT_SIZE_MB,
    ESP_LABEL,
    ESP_MAX_SIZE_MB,
    ESP_MIN_SIZE_MB,
    ESP_SECTOR_SIZE,
    copy_module_zips,
    ensure_uefi_assets,
    find_repo_root,
    parse_deviceinfo_file,
    patch_grub_standalone_config,
    render_grub_cfg,
    resolve_dtb,
    resolve_module_dir,
    sha256_file,
    write_sha256sums,
)

ROOT_IMG_RESERVE_MB = 200


def create_img_file(image_path: str, size_str: str):
    for args in (["truncate", "-s", "0", image_path], ["truncate", "-s", size_str, image_path]):
        result = subprocess.run(args)
        if result.returncode != 0:
            raise Exception(f"Failed to allocate {image_path}")
    return image_path


def create_filesystem(
    device: str,
    blocksize: Optional[int],
    label=None,
    options=[],
    fstype="ext4",
):
    """Creates a new filesystem. Blocksize defaults"""
    labels = ["-L", label] if label else []
    cmd = [f"mkfs.{fstype}", "-F", *labels]
    if blocksize:
        # blocksize can be 4k max due to pagesize
        blocksize = min(blocksize, 4096)
        if fstype.startswith("ext"):
            # blocksize for ext-fs must be >=1024
            blocksize = max(blocksize, 1024)
        cmd += [
            "-b",
            str(blocksize),
        ]
    # NOTE: options is kept for API compatibility but historically not passed;
    # -N 100000 would exhaust inodes on the full Denial rootfs.
    cmd.append(device)
    result = run_root_cmd(cmd)
    if result.returncode != 0:
        raise Exception(
            f"Failed to create {fstype} filesystem on {device} with CMD: {cmd}"
        )


def create_root_fs(device: str, blocksize: Optional[int]):
    create_filesystem(
        device,
        blocksize=blocksize,
        label="kupfer_root",
        options=["-O", "^metadata_csum", "-N", "100000"],
    )


def create_esp_image(esp_img: str, size_mb: int):
    if not (ESP_MIN_SIZE_MB <= size_mb <= ESP_MAX_SIZE_MB):
        raise click.UsageError(
            f"--esp-size-mb must be between {ESP_MIN_SIZE_MB} and "
            f"{ESP_MAX_SIZE_MB} MiB (FAT32 4K sector minimum and elish esp partition size)"
        )
    if not shutil.which("mkfs.vfat"):
        raise Exception(
            "mkfs.vfat not found; install dosfstools (the kupferbootstrap "
            "Docker image includes it)"
        )
    create_img_file(esp_img, f"{size_mb}M")
    cmd = [
        "mkfs.vfat",
        "-F",
        "32",
        "-S",
        str(ESP_SECTOR_SIZE),
        "-n",
        ESP_LABEL,
        esp_img,
    ]
    result = run_cmd(cmd, capture_output=True)
    if result.returncode != 0:
        raise Exception(
            f"Failed to create FAT32 ESP image: {result.stderr.decode(errors='replace')}"
        )


def _run_mtools(args: list[str], as_root: bool = False):
    if not shutil.which(args[0]):
        raise Exception(
            f"{args[0]} not found; install mtools (the kupferbootstrap Docker image includes it)"
        )
    runner = run_root_cmd if as_root else run_cmd
    result = runner(args, env={"MTOOLS_SKIP_CHECK": "1"}, capture_output=True)
    if result.returncode != 0:
        raise Exception(
            f"{' '.join(args)} failed: {result.stderr.decode(errors='replace')}"
        )


def _decompress_gzip(src: str, dst: str):
    with gzip.open(src, "rb") as fin, open(dst, "wb") as fout:
        shutil.copyfileobj(fin, fout)


def populate_esp_image(
    esp_img: str,
    boot_dir: str,
    uefi_bootaa64: str,
    dtb_rel: str,
    dtb_name: str,
    grub_cfg_text: str,
):
    """Populate a freshly formatted FAT32 ESP image from the installed /boot."""
    image_src = os.path.join(boot_dir, "Image")
    image_gz = os.path.join(boot_dir, "Image.gz")
    dtb_src = os.path.join(boot_dir, "dtbs", dtb_rel + ".dtb")
    if not os.path.isfile(dtb_src):
        dtb_src = os.path.join(boot_dir, dtb_name)
    initramfs_src = os.path.join(boot_dir, "initramfs-linux.img")
    if not os.path.isfile(initramfs_src):
        raise Exception(f"initramfs not found in rootfs: {initramfs_src}")
    if not os.path.isfile(dtb_src):
        raise Exception(f"DTB not found in rootfs: {dtb_rel}.dtb")
    if not os.path.isfile(uefi_bootaa64):
        raise Exception(f"UEFI BOOTAA64.EFI not found: {uefi_bootaa64}")

    with tempfile.TemporaryDirectory(prefix="elish-esp-") as tmp:
        grub_cfg = os.path.join(tmp, "grub.cfg")
        with open(grub_cfg, "w", encoding="utf-8") as fd:
            fd.write(grub_cfg_text)
        bootaa64_patched = os.path.join(tmp, "BOOTAA64.EFI")
        with open(bootaa64_patched, "wb") as fd:
            fd.write(patch_grub_standalone_config(uefi_bootaa64, grub_cfg_text))
        if os.path.isfile(image_src):
            image_path = image_src
        elif os.path.isfile(image_gz):
            image_path = os.path.join(tmp, "Image")
            logging.info(f"Decompressing {image_gz} for ESP /Image")
            _decompress_gzip(image_gz, image_path)
        else:
            raise Exception(
                f"neither Image nor Image.gz found in rootfs: {boot_dir}"
            )

        total = sum(
            os.path.getsize(p)
            for p in (
                image_path,
                dtb_src,
                initramfs_src,
                bootaa64_patched,
                grub_cfg,
            )
        )
        esp_size = os.path.getsize(esp_img)
        if total > esp_size - 1024 * 1024:
            raise Exception(
                f"ESP content ({total} bytes) does not fit in esp.img ({esp_size} bytes)"
            )

        _run_mtools(["mmd", "-i", esp_img, "::/EFI", "::/EFI/BOOT"], as_root=True)
        copies = [
            (bootaa64_patched, "::/EFI/BOOT/BOOTAA64.EFI"),
            (grub_cfg, "::/EFI/BOOT/grub.cfg"),
            (image_path, "::/Image"),
            (dtb_src, f"::/{dtb_name}"),
            (initramfs_src, "::/initramfs-linux.img"),
        ]
        for src, dst in copies:
            logging.info(f"ESP: {src} -> {dst}")
            _run_mtools(
                ["mcopy", "-i", esp_img, "-o", "-m", "-p", src, dst],
                as_root=True,
            )


def get_device_name(device: Union[str, Device]) -> str:
    return device.name if isinstance(device, Device) else device


def get_flavour_name(flavour: Union[str, Flavour]) -> str:
    if isinstance(flavour, Flavour):
        return flavour.name
    return flavour


def get_image_name(
    device: Union[str, Device], flavour: Union[str, Flavour], img_type="root"
) -> str:
    return (
        f"{get_device_name(device)}-{get_flavour_name(flavour)}-{img_type}.img"
    )


def get_image_path(
    device: Union[str, Device], flavour: Union[str, Flavour], img_type="root"
) -> str:
    return os.path.join(
        config.get_path("images"), get_image_name(device, flavour, img_type)
    )


def mount_chroot(rootfs_source: str, chroot: DeviceChroot):
    logging.debug(f"Mounting {rootfs_source} at {chroot.path}")
    options = ["loop"] if os.path.isfile(rootfs_source) else []
    chroot.mount_rootfs(rootfs_source, options=options)
    assert os.path.ismount(chroot.path)
    root_makedir(chroot.get_path("boot"))


def apply_rootfs_overlay(chroot_path: str, overlay_root: Optional[str]):
    if not overlay_root:
        logging.warning(
            "rootfs/ overlay not found; skipping. Set KUPFER_ARCH4ELISH_ROOT "
            "or run from the arch4elish-build repository root."
        )
        return
    src = shlex.quote(os.path.join(overlay_root, "rootfs"))
    dst = shlex.quote(chroot_path)
    script = (
        f"tar --owner=0 --group=0 --numeric-owner --xattrs --acls "
        f"-C {src} -cf - . | "
        f"tar --same-owner --xattrs --acls -xpf - -C {dst}"
    )
    logging.info(f"Applying rootfs overlay from {overlay_root}/rootfs")
    result = run_root_cmd(script)
    if result.returncode != 0:
        raise Exception("Failed to apply rootfs/ overlay into root.img")


def install_rootfs(
    rootfs_device: str,
    esp_img: str,
    uefi_bootaa64: str,
    device: Union[str, Device],
    flavour: Flavour,
    arch: Arch,
    packages: list[str],
    use_local_repos: bool,
    profile: Profile,
    overlay_root: Optional[str] = None,
):
    user = profile["username"] or "kupfer"
    chroot = get_device_chroot(
        device=get_device_name(device),
        flavour=flavour.name,
        arch=arch,
        packages=packages,
        use_local_repos=use_local_repos,
    )

    mount_chroot(rootfs_device, chroot)

    chroot.mount_pacman_cache()
    chroot.initialize()
    chroot.activate()
    if profile["skip_create_user"]:
        logging.info("Skipping runtime user creation (skip_create_user=true)")
    else:
        chroot.create_user(
            user=user,
            password=profile["password"],
        )
        copy_ssh_keys(
            chroot,
            user=user,
            allow_fail=True,
        )
    chroot.add_sudo_config(
        config_name="wheel", privilegee="%wheel", password_required=True
    )
    files = {
        "etc/pacman.conf": get_base_distro(arch).get_pacman_conf(
            check_space=True,
            extra_repos=get_kupfer_https(arch).repos,
            in_chroot=True,
        ),
        "etc/hostname": profile["hostname"] or "kupfer",
    }
    for target, content in files.items():
        root_write_file(os.path.join(chroot.path, target.lstrip("/")), content)

    logging.info("Running post-install CMDs")
    for cmd in POST_INSTALL_CMDS:
        result = chroot.run_cmd(cmd)
        assert isinstance(result, subprocess.CompletedProcess)
        if result.returncode != 0:
            raise Exception(f"Error running post-install cmd: {cmd}")

    apply_rootfs_overlay(chroot.path, overlay_root)

    deviceinfo_path = os.path.join(chroot.path, "etc/kupfer/deviceinfo")
    deviceinfo = (
        parse_deviceinfo_file(deviceinfo_path)
        if os.path.isfile(deviceinfo_path)
        else {}
    )
    dtb_rel, dtb_name = resolve_dtb(get_device_name(device), deviceinfo)
    grub_cfg_text = render_grub_cfg(
        dtb_name, deviceinfo.get("deviceinfo_kernel_cmdline", "")
    )
    populate_esp_image(
        esp_img,
        os.path.join(chroot.path, "boot"),
        uefi_bootaa64,
        dtb_rel,
        dtb_name,
        grub_cfg_text,
    )

    logging.info("Preparing to unmount chroot")
    res = chroot.deactivate()
    logging.debug(f"rc: {res}")
    if os.path.ismount(chroot.path):
        result = run_root_cmd(["umount", chroot.path])
        if result.returncode != 0:
            raise Exception(f"Failed to unmount rootfs at {chroot.path}")


@click.group(name="image")
def cmd_image():
    """Build and inspect device images"""


sectorsize_option = click.option(
    "-b",
    "--sector-size",
    help="Override the device's sector size",
    type=int,
    default=None,
)


@cmd_image.command(name="build")
@click.argument("profile_name", required=False)
@click.option(
    "--local-repos/--no-local-repos",
    "-l/-L",
    help="Whether to use local package repos at all or only use HTTPS repos.",
    default=True,
    show_default=True,
    is_flag=True,
)
@click.option(
    "--build-pkgs/--no-build-pkgs",
    "-p/-P",
    help="Whether to build missing/outdated local packages if local repos are enabled.",
    default=True,
    show_default=True,
    is_flag=True,
)
@click.option(
    "--no-download-pkgs",
    help="Disable trying to download packages instead of building if building is enabled.",
    default=False,
    is_flag=True,
)
@click.option(
    "--esp-size-mb",
    type=int,
    default=ESP_DEFAULT_SIZE_MB,
    show_default=True,
    help="Size of the FAT32 ESP image in MiB.",
)
@click.option(
    "--module-dir",
    type=click.Path(exists=True, file_okay=False),
    default=None,
    help="Directory containing elish-uefi-boot-{magisk,ksu}-*.zip.",
)
@click.option(
    "--rootfs-overlay",
    type=click.Path(exists=True, file_okay=False),
    default=None,
    help="Repository root containing rootfs/ to overlay (default: auto-detect).",
)
@sectorsize_option
def cmd_build(
    profile_name: Optional[str] = None,
    local_repos: bool = True,
    build_pkgs: bool = True,
    no_download_pkgs=False,
    esp_size_mb: int = ESP_DEFAULT_SIZE_MB,
    module_dir: Optional[str] = None,
    rootfs_overlay: Optional[str] = None,
    sector_size: Optional[int] = None,
):
    """
    Build a device image (root.img, FAT32 esp.img, uefi.img, module zips).

    Unless overridden, required packages will be built or preferably downloaded
    from HTTPS repos.  The repository rootfs/ overlay is applied automatically
    when it can be found.
    """

    config.enforce_profile_device_set()
    config.enforce_profile_flavour_set()
    enforce_wrap()
    _check_kbs_version(init_pkgbuilds=True)
    device = get_profile_device(profile_name)
    arch = device.arch
    profile: Profile = config.get_profile(profile_name)
    flavour = get_profile_flavour(profile_name)
    rootfs_size_mb = flavour.parse_flavourinfo().rootfs_size * 1000 + int(
        profile.size_extra_mb
    )
    root_img_size_mb = rootfs_size_mb - ROOT_IMG_RESERVE_MB
    if root_img_size_mb <= 0:
        raise click.UsageError("rootfs size must be larger than 200 MiB")

    repo_root = find_repo_root()
    if rootfs_overlay:
        repo_root = os.path.dirname(os.path.abspath(rootfs_overlay))
        if os.path.basename(os.path.abspath(rootfs_overlay)) != "rootfs":
            # Allow passing either the repo root or the rootfs directory itself.
            if os.path.isdir(os.path.join(rootfs_overlay, "rootfs")):
                repo_root = rootfs_overlay
    resolved_module_dir = resolve_module_dir(module_dir, repo_root)
    uefi_boot_img, uefi_bootaa64 = ensure_uefi_assets()

    packages = BASE_LOCAL_PACKAGES + [
        device.package.name,
        flavour.pkgbuild.name,
    ]
    packages_extra = BASE_PACKAGES + profile.pkgs_include

    if arch != config.runtime.arch:
        build_enable_qemu_binfmt(arch)

    if local_repos and build_pkgs:
        logging.info("Making sure all packages are built")
        # enforce that local base packages are built
        pkgbuilds = set(
            filter_pkgbuilds(
                packages, arch=arch, allow_empty_results=False, use_paths=False
            )
        )
        # extra packages might be a mix of package names that are in our PKGBUILDs and packages from the base distro
        pkgbuilds |= set(
            filter_pkgbuilds(
                packages_extra,
                arch=arch,
                allow_empty_results=True,
                use_paths=False,
            )
        )
        build_packages(pkgbuilds, arch, try_download=not no_download_pkgs)

    sector_size = sector_size or device.get_image_sectorsize()
    images_dir = config.get_path("images")
    makedir(images_dir)
    root_img = get_image_path(device, flavour, "root")
    esp_img = get_image_path(device, flavour, "esp")
    uefi_img = get_image_path(device, flavour, "uefi")

    logging.info(f"Creating root filesystem image at {root_img}")
    create_img_file(root_img, f"{root_img_size_mb}M")
    create_root_fs(root_img, sector_size)

    logging.info(f"Creating FAT32 ESP image at {esp_img}")
    create_esp_image(esp_img, esp_size_mb)

    install_rootfs(
        root_img,
        esp_img,
        uefi_bootaa64,
        device,
        flavour,
        arch,
        list(set(packages) | set(packages_extra)),
        local_repos,
        profile,
        overlay_root=repo_root,
    )

    logging.info(f"Copying UEFI boot image to {uefi_img}")
    shutil.copyfile(uefi_boot_img, uefi_img)

    module_zips = copy_module_zips(resolved_module_dir, images_dir)
    sums_path = write_sha256sums(
        images_dir, [root_img, esp_img, uefi_img, *module_zips]
    )

    logging.info("Done! Build artifacts:")
    for path in [root_img, esp_img, uefi_img, *module_zips, sums_path]:
        logging.info(f"  {path} ({os.path.getsize(path)} bytes)")


@cmd_image.command(name="inspect")
@click.option("--shell", "-s", is_flag=True)
@click.argument("profile", required=False)
def cmd_inspect(
    profile: Optional[str] = None,
    shell: bool = False,
):
    """Mount root.img and esp.img for inspection."""
    config.enforce_profile_device_set()
    config.enforce_profile_flavour_set()
    enforce_wrap()
    _check_kbs_version(init_pkgbuilds=True)
    device = get_profile_device(profile)
    arch = device.arch
    flavour = get_profile_flavour(profile).name

    chroot = get_device_chroot(device.name, flavour, arch)
    root_img = get_image_path(device, flavour, "root")
    esp_img = get_image_path(device, flavour, "esp")
    if not os.path.isfile(root_img):
        raise Exception(f"root image not found: {root_img}")
    mount_chroot(root_img, chroot)
    if os.path.isfile(esp_img):
        chroot.mount(esp_img, "/boot", options=["loop"], fail_if_mounted=True)

    logging.info(f"Inspect the rootfs image at {chroot.path}")

    if shell:
        chroot.initialized = True
        chroot.activate()
        if arch != config.runtime.arch:
            logging.info("Installing requisites for foreign-arch shell")
            build_enable_qemu_binfmt(arch)
        logging.info("Starting inspection shell")
        chroot.run_cmd("/bin/bash")
    else:
        pause()
