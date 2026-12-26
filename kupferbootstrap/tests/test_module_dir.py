import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from kupferbootstrap.image import uefi
from kupferbootstrap.wrapper.docker import DockerWrapper


class ModuleDirResolutionTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.tmp = Path(self._tmp.name)
        self.repo = self.tmp / "arch4elish"
        self.repo.mkdir()
        self.images = self.tmp / "images"
        self.images.mkdir()
        self._env = mock.patch.dict(os.environ, {}, clear=False)
        self._env.start()
        for key in ("ELISH_MODULE_DIR", "KSHIM_ROOT"):
            os.environ.pop(key, None)
        self._get_path = mock.patch.object(
            uefi.config, "get_path", return_value=str(self.images)
        )
        self._get_path.start()

    def tearDown(self):
        self._get_path.stop()
        self._env.stop()
        self._tmp.cleanup()

    def make_module(self, path: Path) -> Path:
        path.mkdir(parents=True, exist_ok=True)
        (path / "elish-uefi-boot-magisk-v1.0.0.zip").write_bytes(b"zip")
        return path

    def test_prefers_in_repo_over_sibling(self):
        sibling = self.make_module(self.tmp / "kShimC4elish" / "out" / "module")
        in_repo = self.make_module(
            self.repo / "kShimC4elish" / "out" / "module"
        )
        self.assertEqual(
            uefi.resolve_module_dir(None, str(self.repo)), str(in_repo)
        )
        self.assertNotEqual(str(in_repo), str(sibling))

    def test_falls_back_to_sibling_layout(self):
        sibling = self.make_module(self.tmp / "kShimC4elish" / "out" / "module")
        self.assertEqual(
            uefi.resolve_module_dir(None, str(self.repo)), str(sibling)
        )

    def test_explicit_env_and_kshim_root_override_default(self):
        self.make_module(self.repo / "kShimC4elish" / "out" / "module")
        env_dir = self.make_module(self.tmp / "env-modules")
        os.environ["ELISH_MODULE_DIR"] = str(env_dir)
        self.assertEqual(
            uefi.resolve_module_dir(None, str(self.repo)), str(env_dir)
        )
        kshim_root = self.tmp / "elsewhere"
        kshim_dir = self.make_module(kshim_root / "out" / "module")
        os.environ.pop("ELISH_MODULE_DIR")
        os.environ["KSHIM_ROOT"] = str(kshim_root)
        self.assertEqual(
            uefi.resolve_module_dir(None, str(self.repo)), str(kshim_dir)
        )

    def test_cli_module_dir_has_highest_priority(self):
        self.make_module(self.repo / "kShimC4elish" / "out" / "module")
        cli_dir = self.make_module(self.tmp / "cli-modules")
        self.assertEqual(
            uefi.resolve_module_dir(str(cli_dir), str(self.repo)),
            str(cli_dir),
        )

    def test_images_module_cache_fallback(self):
        images_dir = self.make_module(self.images / "module")
        self.assertEqual(
            uefi.resolve_module_dir(None, str(self.repo)), str(images_dir)
        )

    def test_error_lists_tried_paths_and_clone_hint(self):
        with self.assertRaises(Exception) as ctx:
            uefi.resolve_module_dir(None, str(self.repo))
        msg = str(ctx.exception)
        self.assertIn("Tried:", msg)
        self.assertIn("kShimC4elish/out/module", msg)
        self.assertIn("git clone", msg)
        self.assertIn("--module-dir", msg)


class DockerModuleMountTest(unittest.TestCase):
    def test_cli_module_dir_parsing(self):
        self.assertEqual(
            DockerWrapper._cli_module_dir(
                ["image", "build", "--module-dir", "/tmp/mod"]
            ),
            "/tmp/mod",
        )
        self.assertEqual(
            DockerWrapper._cli_module_dir(
                ["image", "build", "--module-dir=/tmp/mod"]
            ),
            "/tmp/mod",
        )
        self.assertIsNone(DockerWrapper._cli_module_dir(["image", "build"]))

    def test_find_host_module_dir_prefers_in_repo(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            repo = root / "arch4elish"
            repo.mkdir()
            sibling = root / "kShimC4elish" / "out" / "module"
            sibling.mkdir(parents=True)
            (sibling / "elish-uefi-boot-magisk-v1.0.0.zip").write_bytes(b"x")
            in_repo = repo / "kShimC4elish" / "out" / "module"
            in_repo.mkdir(parents=True)
            (in_repo / "elish-uefi-boot-magisk-v1.0.0.zip").write_bytes(b"x")
            wrapper = DockerWrapper()
            wrapper.argv_override = ["image", "build"]
            with mock.patch.dict(os.environ, {}, clear=False), mock.patch.object(
                uefi.config, "get_path", return_value=str(root / "images")
            ):
                for key in ("ELISH_MODULE_DIR", "KSHIM_ROOT"):
                    os.environ.pop(key, None)
                found = wrapper._find_host_module_dir(str(repo))
            self.assertEqual(found, str(in_repo))
            with mock.patch.dict(os.environ, {}, clear=False), mock.patch.object(
                uefi.config, "get_path", return_value=str(root / "images")
            ):
                for key in ("ELISH_MODULE_DIR", "KSHIM_ROOT"):
                    os.environ.pop(key, None)
                mounts, env = wrapper._module_mount_args(str(repo))
            self.assertEqual(mounts, {})
            self.assertEqual(env, [])

    def test_external_module_dir_mounted_at_fixed_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            repo = root / "arch4elish"
            repo.mkdir()
            external = root / "anywhere" / "module"
            external.mkdir(parents=True)
            (external / "elish-uefi-boot-magisk-v1.0.0.zip").write_bytes(b"x")
            wrapper = DockerWrapper()
            wrapper.argv_override = [
                "image",
                "build",
                "--module-dir",
                str(external),
            ]
            with mock.patch.dict(os.environ, {}, clear=False), mock.patch.object(
                uefi.config, "get_path", return_value=str(root / "images")
            ):
                for key in ("ELISH_MODULE_DIR", "KSHIM_ROOT"):
                    os.environ.pop(key, None)
                mounts, env = wrapper._module_mount_args(str(repo))
            self.assertEqual(
                mounts, {os.path.realpath(external): "/elish-module:ro"}
            )
            self.assertEqual(env, ["-e", "ELISH_MODULE_DIR=/elish-module"])


if __name__ == "__main__":
    unittest.main()
