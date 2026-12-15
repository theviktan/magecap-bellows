"""Imports a packed game's Python files from its pack (Assets.bpak).

An exported game's assets are one pack file, so there is no Assets folder for Python to read. The
engine installs PackedAssetFinder last on sys.meta_path, where the asset folder would have been last
on sys.path: the standard library and the engine's modules still come first. It finds the same
modules the folder would give: Name.py, packages with an __init__.py, and folders without one
(namespace packages, as in "from Scripts import Helper").
"""

import importlib.abc
import importlib.machinery
import importlib.util
import sys

import _bellows

_NOTHING, _FILE, _FOLDER = 0, 1, 2


class PackedAssetLoader(importlib.abc.InspectLoader):
    """Runs one Python file from the pack."""

    def __init__(self, asset_path: str, origin: str, is_package: bool) -> None:
        self._asset_path = asset_path
        self._origin = origin
        self._is_package = is_package

    def create_module(self, spec):
        return None

    def is_package(self, fullname: str) -> bool:
        return self._is_package

    def get_source(self, fullname: str) -> str:
        data = _bellows._packed_asset(self._asset_path)
        if data is None:
            raise ImportError(f"'{self._asset_path}' could not be read from the game's pack", name=fullname)
        return importlib.util.decode_source(data)

    def get_code(self, fullname: str):
        return compile(self.get_source(fullname), self._origin, "exec", dont_inherit=True)

    def exec_module(self, module) -> None:
        exec(self.get_code(module.__name__), module.__dict__)


class PackedAssetFinder(importlib.abc.MetaPathFinder):
    """Finds modules in the pack, as the asset folder on sys.path finds them on disk."""

    def __init__(self, folder: str) -> None:
        self._folder = folder.rstrip("/\\")

    def _relative(self, location: str):
        location = location.replace("\\", "/")
        prefix = self._folder.replace("\\", "/") + "/"
        return location[len(prefix):] if location.startswith(prefix) else None

    def find_spec(self, fullname: str, path=None, target=None):
        name = fullname.rpartition(".")[2]
        if path is None:
            bases = [""]
        else:
            # Inside a package: only the ones that live in the pack.
            bases = [base + "/" for base in (self._relative(location) for location in path) if base is not None]
        for base in bases:
            stem = base + name
            if _bellows._packed_asset_kind(stem + "/__init__.py") == _FILE:
                return self._spec(fullname, stem + "/__init__.py", stem)
            if _bellows._packed_asset_kind(stem + ".py") == _FILE:
                return self._spec(fullname, stem + ".py", None)
        for base in bases:
            stem = base + name
            if _bellows._packed_asset_kind(stem) == _FOLDER:
                spec = importlib.machinery.ModuleSpec(fullname, None, is_package=True)
                spec.submodule_search_locations = [self._folder + "/" + stem]
                return spec
        return None

    def _spec(self, fullname: str, asset_path: str, package_folder):
        origin = self._folder + "/" + asset_path
        loader = PackedAssetLoader(asset_path, origin, package_folder is not None)
        spec = importlib.util.spec_from_loader(fullname, loader, origin=origin, is_package=package_folder is not None)
        if package_folder is not None:
            spec.submodule_search_locations = [self._folder + "/" + package_folder]
        spec.has_location = True
        return spec


def install(folder: str) -> None:
    """Adds the finder for the game's asset folder, once."""
    for finder in sys.meta_path:
        if isinstance(finder, PackedAssetFinder):
            return
    sys.meta_path.append(PackedAssetFinder(folder))


def spec_for_script(module_name: str, asset_path: str, folder: str):
    """The import spec of a script component's file in the pack."""
    origin = folder.rstrip("/\\") + "/" + asset_path
    spec = importlib.util.spec_from_loader(module_name, PackedAssetLoader(asset_path, origin, False), origin=origin)
    # Sets __file__, as a script read from the folder has it.
    spec.has_location = True
    return spec
