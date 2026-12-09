#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# Boom Boom Rocket - Linux importer, used by "Boom Boom Rocket.sh".
#
# Imports the player's own Xbox 360 Boom Boom Rocket package (or an unpacked
# copy of it) into resources/assets, and the optional Boom Boom Rock Pack DLC
# into resources/userdata, with the same checks and results as the Windows
# launcher (setup/StfsPackage.cs, setup/InstallEngine.cs PatchLabels and
# setup/launcher/PortableGame.cs). The STFS block addressing follows
# tools/Extract-STFS.ps1 (Velocity's algorithm). Malformed packages fail
# closed: bad paths, cycles and short reads stop the import before anything
# in resources changes.
#
#   bbr_import.py status   <resources>            exit 0 when the game is imported
#   bbr_import.py prepare  <resources>            refresh text patches / config
#   bbr_import.py base     <resources> <path>     package, a folder holding it, unpacked folder or default.xex
#   bbr_import.py game     <resources> <path>     "--prepare": base (and any DLC in that folder), with
#                                                 "progress" and "wrong-input game" lines on stdout
#   bbr_import.py dlc      <resources> <package>  Boom Boom Rock Pack DLC
#   bbr_import.py kind     <path>                 prints base, dlc, unpacked, several or other
#   bbr_import.py find     <folder>...            prints base packages found there
#
# Messages for the player go to stderr as "BBR: ..." lines; the last one is
# the reason when the exit code is not 0.

import hashlib
import json
import os
import secrets
import shutil
import sys
import uuid

TITLE_ID = 0x5841086A
BASE_TYPE = 0xD0000
DLC_TYPE = 2
SUPPORTED_XEX_SHA256 = "B1BC45589CEC79E375E23FC48C122FA5902A2DFD6E3C9C765064DCD9E1A8709B"
REQUIRED_ASSETS = ["default.xex", "Content/contents.txt", "UI/Text/English.ini", "Textures/CityTextures.xpr"]
LANGUAGE_FILES = ["English.ini", "French.ini", "german.ini", "Italian.ini", "spanish.ini"]
ASSET_PATCH_VERSION = 1
DLC_CONTENT = "userdata/0000000000000000/5841086A"
HERE = os.path.dirname(os.path.abspath(__file__))


class ImportError_(Exception):
    pass


class WrongInput(ImportError_):
    """The copy the player chose is not one this version can use."""


PROGRESS = None  # (start, size) of the bar the current step fills, for "game"


def progress(fraction, text):
    if PROGRESS is None:
        return
    start, size = PROGRESS
    value = max(0.0, min(1.0, start + size * fraction))
    print("progress %.2f %s" % (value, " ".join(text.split()) or "Working"), flush=True)


def fail(message):
    raise ImportError_(message)


def say(message):
    print("BBR: " + message, file=sys.stderr, flush=True)


def be32(b, p):
    return int.from_bytes(b[p:p + 4], "big")


def le24(b, p):
    return b[p] | (b[p + 1] << 8) | (b[p + 2] << 16)


def check_name(name):
    stem = name.split(".")[0].upper()
    reserved = {"CON", "PRN", "AUX", "NUL"} | {f"COM{i}" for i in range(1, 10)} | {f"LPT{i}" for i in range(1, 10)}
    if (not name.strip() or name in (".", "..") or name.endswith(".") or name.endswith(" ")
            or any(c in '<>:"/\\|?*' or ord(c) < 32 or ord(c) > 126 for c in name) or stem in reserved):
        fail("Unsafe package filename: " + name)


class Stfs:
    """Reader for one Boom Boom Rocket STFS package (LIVE / PIRS / CON)."""

    def __init__(self, path, dlc):
        self.f = open(path, "rb")
        try:
            self.length = os.fstat(self.f.fileno()).st_size
            if self.length < 0xA000:
                fail("Select the original Xbox 360 package file, not a ZIP or an extracted XEX.")
            self.header = self.read(0, 0xA000)
            h = self.header
            if h[:4] not in (b"LIVE", b"PIRS", b"CON "):
                fail("Select the original Xbox 360 package file, not a ZIP or an extracted XEX.")
            if be32(h, 0x360) != TITLE_ID:
                fail("This package belongs to a different game. Select Boom Boom Rocket.")
            if be32(h, 0x344) != (DLC_TYPE if dlc else BASE_TYPE):
                fail("This is the Boom Boom Rock Pack DLC, not the game. Import the game first, then add the DLC with --dlc."
                     if be32(h, 0x344) == DLC_TYPE else
                     "This is the base game package, not the DLC." if dlc else
                     "This package is not the Boom Boom Rocket game.")
            self.hash_base = (be32(h, 0x340) + 0xFFF) & ~0xFFF
            if self.hash_base < 0xA000 or self.hash_base >= self.length:
                fail("Invalid STFS header size.")
            self.shift = 0 if h[0x37B] & 1 else 1
            self.display_name = h[0x411:0x511].decode("utf-16-be", "replace").split("\0")[0]
            self.content_id = h[0x32C:0x340].hex().upper()
            self.content_name = self.content_id
            original = os.path.basename(path).upper()
            if (original.startswith(self.content_id) and len(original) in (40, 42)
                    and all(c in "0123456789ABCDEF" for c in original)):
                self.content_name = original
            self.license_mask = 0
            for i in range(16):
                if be32(h, 0x230 + i * 16 + 12) != 0:
                    self.license_mask |= be32(h, 0x230 + i * 16 + 8)
            self.read_tables()
        except BaseException:
            self.f.close()
            raise

    def close(self):
        self.f.close()

    def read(self, offset, count):
        if offset < 0 or offset > self.length - count:
            fail("The package is incomplete or damaged (data lies outside the file).")
        self.f.seek(offset)
        data = self.f.read(count)
        if len(data) != count:
            fail("Package ended unexpectedly.")
        return data

    def address(self, block):
        if block < 0 or block >= 0xFFFFFE:
            fail("STFS block chain ended early.")
        s = self.shift
        backing = block + (((block + 0xAA) // 0xAA) << s)
        if block >= 0xAA:
            backing += ((block + 0x70E4) // 0x70E4) << s
        if block >= 0x70E4:
            backing += 1 << s
        return self.hash_base + backing * 4096

    def next_block(self, block):
        s = self.shift
        hash_block = 0
        if block >= 0xAA:
            hash_block = (block // 0xAA) * (0xAB if s == 0 else 0xAC) + ((block // 0x70E4 + 1) << s)
            if block // 0x70E4 != 0:
                hash_block += 1 << s
        b = self.read(self.hash_base + hash_block * 4096 + (block % 0xAA) * 24 + 21, 3)
        nxt = (b[0] << 16) | (b[1] << 8) | b[2]
        if nxt >= 0xFFFFFE:
            fail("STFS block chain ended early.")
        return nxt

    def read_tables(self):
        h = self.header
        table_count = h[0x37C] | (h[0x37D] << 8)
        block = le24(h, 0x37E)
        if table_count < 1 or table_count > 4096:
            fail("Invalid STFS file table.")
        self.entries = []
        visited = set()
        for t in range(table_count):
            if block in visited:
                fail("Cyclic STFS file table.")
            visited.add(block)
            table = self.read(self.address(block), 4096)
            for i in range(64):
                p = i * 64
                length = table[p + 0x28] & 63
                if length == 0:
                    continue
                if length > 40:
                    fail("Invalid STFS filename length.")
                name = table[p:p + length].decode("ascii", "replace")
                check_name(name)
                e = {
                    "index": t * 64 + i, "name": name,
                    "parent": (table[p + 0x32] << 8) | table[p + 0x33],
                    "block": le24(table, p + 0x2F), "blocks": le24(table, p + 0x29),
                    "size": be32(table, p + 0x34),
                    "dir": bool(table[p + 0x28] & 128), "consecutive": bool(table[p + 0x28] & 64),
                }
                if not e["dir"] and (e["size"] > self.length or e["size"] > e["blocks"] * 4096):
                    fail("Invalid size for " + name)
                self.entries.append(e)
            if t + 1 < table_count:
                block = self.next_block(block)
        by_index = {e["index"]: e for e in self.entries}
        names = set()
        self.total = 0
        for e in self.entries:
            relative = e["name"]
            parent = e["parent"]
            seen = set()
            while parent != 0xFFFF:
                d = by_index.get(parent)
                if parent in seen or d is None or not d["dir"]:
                    fail("Invalid STFS directory tree.")
                seen.add(parent)
                relative = d["name"] + "/" + relative
                parent = d["parent"]
                if len(relative) > 180:
                    fail("Package path is too long.")
            if relative.lower() in names:
                fail("Duplicate package path: " + relative)
            names.add(relative.lower())
            e["path"] = relative
            if not e["dir"]:
                self.total += e["size"]
        if not self.entries or self.total == 0 or self.total > self.length * 4:
            fail("The package contains no usable game data.")

    def chunks(self, e):
        remaining, block, seen = e["size"], e["block"], set()
        while remaining > 0:
            if block in seen:
                fail("Cyclic STFS file chain: " + e["path"])
            seen.add(block)
            count = min(4096, remaining)
            yield self.read(self.address(block), count)
            remaining -= count
            if remaining > 0:
                block = block + 1 if e["consecutive"] else self.next_block(block)

    def read_file(self, relative):
        for e in self.entries:
            if not e["dir"] and e["path"].lower() == relative.lower():
                if e["size"] > 64 * 1024 * 1024:
                    break
                return b"".join(self.chunks(e))
        fail("Missing or oversized package file: " + relative)

    def extract(self, root):
        os.makedirs(root, exist_ok=True)
        done, last = 0, -1
        for e in self.entries:
            path = os.path.join(root, *e["path"].split("/"))
            if e["dir"]:
                os.makedirs(path, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "xb") as out:
                for data in self.chunks(e):
                    out.write(data)
                    done += len(data)
                    percent = done * 100 // self.total
                    if percent != last and percent % 10 == 0:
                        last = percent
                        say(f"importing {percent}%")

    def write_dlc_header(self, path):
        # SDK 0.9.0: XCONTENT_DATA 0x134, 4-byte pad, XUID at 0x138, title at
        # 0x140, struct size 0x148; then the host little-endian license mask.
        b = bytearray(0x148 if self.license_mask == 0 else 0x14C)
        b[0:4] = (1).to_bytes(4, "big")
        b[4:8] = (2).to_bytes(4, "big")
        b[0x140:0x144] = TITLE_ID.to_bytes(4, "big")
        name = self.display_name[:127].encode("utf-16-be")
        b[8:8 + len(name)] = name
        cid = self.content_name.encode("ascii")
        b[0x108:0x108 + len(cid)] = cid
        if self.license_mask:
            b[0x148:0x14C] = self.license_mask.to_bytes(4, "little")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as out:
            out.write(b)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest().upper()


def check_xex(data_or_path):
    digest = (hashlib.sha256(data_or_path).hexdigest().upper() if isinstance(data_or_path, bytes)
              else sha256_file(data_or_path))
    if digest != SUPPORTED_XEX_SHA256:
        fail("This copy holds a different revision of Boom Boom Rocket (default.xex), which this version does not support. Your installed game has not been changed.")


def has_required(folder):
    return all(os.path.isfile(os.path.join(folder, *p.split("/"))) for p in REQUIRED_ASSETS)


def pc_strings():
    with open(os.path.join(HERE, "pc-strings.txt"), encoding="utf-8-sig") as f:
        lines = [line for line in f.read().replace("\r\n", "\n").split("\n") if line]
    if len(lines) != 197:
        fail("pc-strings.txt is damaged. Extract the whole download again.")
    return lines


def patch_labels(assets):
    """Appends the PC settings labels, exactly as InstallEngine.PatchLabels does."""
    lines = pc_strings()
    text_dir = os.path.join(assets, "UI", "Text")
    present = {n.lower(): n for n in os.listdir(text_dir)} if os.path.isdir(text_dir) else {}
    for language in LANGUAGE_FILES:
        actual = present.get(language.lower())
        if actual is None:
            continue
        path = os.path.join(text_dir, actual)
        with open(path, "rb") as f:
            b = f.read()
        if len(b) < 2 or b[0] != 0xFF or b[1] != 0xFE or len(b) % 2:
            fail("Unexpected text encoding: " + language)
        text = b[2:].decode("utf-16-le")
        changed = False
        for line in lines:
            separator = line.find(" =")
            if separator < 0:
                fail("Invalid PC label.")
            key = line[:separator]
            if key + " =" in text:
                continue
            text = text.rstrip("\0\r\n") + "\r\n" + line + "\r\n"
            changed = True
        if changed:
            temp = path + ".bbr-tmp"
            with open(temp, "wb") as f:
                f.write(b"\xff\xfe" + text.encode("utf-16-le"))
            os.replace(temp, path)


def player_names():
    allowed = set("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-")
    names, seen = [], set()
    with open(os.path.join(HERE, "PlayerNames.txt"), encoding="utf-8-sig") as f:
        for raw in f.read().replace("\r", "\n").split("\n"):
            name = raw.strip()
            if 0 < len(name) <= 15 and set(name) <= allowed and name.lower() not in seen:
                seen.add(name.lower())
                names.append(name)
    if len(names) < 2:
        fail("PlayerNames.txt is damaged. Extract the whole download again.")
    one = secrets.randbelow(len(names))
    two = secrets.randbelow(len(names) - 1)
    if two >= one:
        two += 1
    return names[one], names[two]


class Install:
    def __init__(self, resources):
        self.res = os.path.abspath(resources)
        self.assets = os.path.join(self.res, "assets")
        self.manifest_path = os.path.join(self.res, "import-manifest.json")
        self.config = os.path.join(self.res, "boom_boom_rocket.toml")

    def manifest(self):
        try:
            with open(self.manifest_path, encoding="utf-8-sig") as f:
                m = json.load(f)
            if m.get("schema") == 1 and m.get("xexSha256") == SUPPORTED_XEX_SHA256:
                return m
        except (OSError, ValueError, AttributeError):
            pass
        return {"schema": 1, "xexSha256": SUPPORTED_XEX_SHA256, "assetPatchVersion": ASSET_PATCH_VERSION, "dlc": []}

    def ready(self):
        try:
            with open(self.manifest_path, encoding="utf-8-sig") as f:
                m = json.load(f)
        except (OSError, ValueError):
            return False
        return (isinstance(m, dict) and m.get("schema") == 1 and m.get("xexSha256") == SUPPORTED_XEX_SHA256
                and has_required(self.assets))

    def write_manifest(self, m):
        m["assetPatchVersion"] = ASSET_PATCH_VERSION
        temp = self.manifest_path + ".tmp"
        with open(temp, "w", encoding="utf-8") as f:
            json.dump(m, f, separators=(",", ":"))
        os.replace(temp, self.manifest_path)

    def fresh_config(self):
        if os.path.exists(self.config):
            return
        with open(os.path.join(self.res, "defaults.toml"), encoding="utf-8-sig") as f:
            text = f.read()
        one, two = player_names()
        text = text.rstrip("\r\n") + "\n\n# Names chosen once for this portable installation.\n" + \
            f'bbr_player_one_name = "{one}"\nbbr_player_two_name = "{two}"\n'
        temp = self.config + ".tmp"
        with open(temp, "w", encoding="utf-8") as f:
            f.write(text)
        os.replace(temp, self.config)

    def custom_user_data(self):
        try:
            with open(os.path.join(self.res, "userdata-location.txt"), encoding="utf-8-sig") as f:
                value = f.read().strip()
            return value or None
        except OSError:
            return None

    def new_stage(self):
        stage = os.path.join(self.res, ".import-" + uuid.uuid4().hex)
        os.makedirs(stage)
        return stage

    def recover(self):
        """Puts back the old assets if an import was cut off mid-swap, then clears stages."""
        for name in os.listdir(self.res):
            if not name.startswith(".import-"):
                continue
            stage = os.path.join(self.res, name)
            backup = os.path.join(stage, "previous-assets")
            if os.path.isdir(backup) and not os.path.exists(self.assets):
                os.rename(backup, self.assets)
            shutil.rmtree(stage, ignore_errors=True)

    def swap_assets(self, data):
        stage = os.path.dirname(data)
        backup = os.path.join(stage, "previous-assets")
        if os.path.exists(self.assets):
            os.rename(self.assets, backup)
        try:
            os.rename(data, self.assets)
        except OSError:
            if os.path.isdir(backup):
                os.rename(backup, self.assets)
            raise

    def import_base(self, source):
        source = os.path.abspath(source)
        self.recover()
        unpacked = unpacked_folder(source)
        if not unpacked and os.path.basename(source).lower() == "default.xex":
            fail_wrong("That folder is missing required game files. Choose the folder that holds default.xex.")
        if not unpacked:
            source = base_package_in(source)
        stage = self.new_stage()
        try:
            data = os.path.join(stage, "data")
            try:
                if unpacked:
                    if os.path.commonpath([unpacked, self.res]) in (unpacked, self.res):
                        fail("Move the unpacked game files into their own folder, outside this game's resources folder.")
                    say("checking default.xex")
                    progress(0.0, "Checking default.xex")
                    check_xex(os.path.join(unpacked, "default.xex"))
                    say("copying the unpacked game files")
                    progress(0.1, "Copying the unpacked game files")
                    shutil.copytree(unpacked, data, symlinks=False)
                else:
                    package = Stfs(source, False)
                    try:
                        say("checking default.xex")
                        progress(0.0, "Checking default.xex")
                        check_xex(package.read_file("default.xex"))
                        progress(0.1, "Extracting the game package")
                        package.extract(data)
                    finally:
                        package.close()
                if not has_required(data):
                    fail("The package is missing required game files.")
                check_xex(os.path.join(data, "default.xex"))
            except WrongInput:
                raise
            except ImportError_ as error:
                raise WrongInput(str(error)) from None
            progress(0.85, "Applying the PC text")
            patch_labels(data)
            self.swap_assets(data)
            m = self.manifest()
            self.write_manifest(m)
            self.fresh_config()
            os.makedirs(os.path.join(self.res, "userdata"), exist_ok=True)
        finally:
            shutil.rmtree(stage, ignore_errors=True)
        progress(1.0, "Game files imported")
        say("game files imported")

    def import_dlc(self, source):
        self.recover()
        if not self.ready():
            fail("Import the base game before the DLC.")
        custom = self.custom_user_data()
        if custom and not os.path.isdir(custom):
            fail("Your save folder is not available: " + custom + ". Reconnect its drive, or choose another save folder.")
        user_root = custom or os.path.join(self.res, "userdata")
        content = os.path.join(user_root, *DLC_CONTENT.split("/")[1:])
        progress(0.0, "Checking the DLC package")
        package = Stfs(source, True)
        stage = self.new_stage()
        try:
            installed = os.path.join(content, "00000002")
            if os.path.isdir(installed):
                for name in sorted(os.listdir(installed)):
                    if name.upper().startswith(package.content_id) and len(name) in (40, 42):
                        package.content_name = name
                        break
            data = os.path.join(stage, "data")
            progress(0.1, "Extracting " + (package.display_name or "the DLC"))
            package.extract(data)
            header = os.path.join(stage, "dlc.header")
            package.write_dlc_header(header)
            target = os.path.join(installed, package.content_name)
            header_target = os.path.join(content, "Headers", "00000002", package.content_name + ".header")
            os.makedirs(installed, exist_ok=True)
            os.makedirs(os.path.dirname(header_target), exist_ok=True)
            previous = os.path.join(stage, "previous-dlc")
            if os.path.exists(target):
                shutil.move(target, previous)
            try:
                shutil.move(data, target)
            except OSError:
                if os.path.exists(previous):
                    shutil.move(previous, target)
                raise
            shutil.copyfile(header, header_target + ".tmp")
            os.replace(header_target + ".tmp", header_target)
            m = self.manifest()
            m["dlc"] = sorted(set((m.get("dlc") or []) + [package.content_id]))
            self.write_manifest(m)
            self.fresh_config()
        finally:
            package.close()
            shutil.rmtree(stage, ignore_errors=True)
        progress(1.0, "DLC imported")
        say("DLC imported: " + (package.display_name or package.content_name))

    def prepare(self):
        """Every start: finish a cut-off import, refresh the PC text patches when
        this release has newer ones, and make the config if it is missing."""
        self.recover()
        if not self.ready():
            return False
        m = self.manifest()
        if m.get("assetPatchVersion") != ASSET_PATCH_VERSION:
            patch_labels(self.assets)
            self.write_manifest(m)
        self.fresh_config()
        return True


def package_kind(path):
    try:
        if unpacked_folder(path):
            return "unpacked"
        if os.path.isdir(path):
            # A folder holding the package, as Xbox content folders leave it
            # (5841086A/000D0000/<file>), the same as the Windows launcher.
            base = find_packages([path], "base")
            if len(base) > 1:
                return "several"
            if base:
                return "base"
            return "dlc" if find_packages([path], "dlc") else "other"
        if os.path.basename(path).lower() == "default.xex":
            return "other"
        if os.path.getsize(path) < 0xA000:
            return "other"
        with open(path, "rb") as f:
            h = f.read(0x380)
        if h[:4] not in (b"LIVE", b"PIRS", b"CON ") or be32(h, 0x360) != TITLE_ID:
            return "other"
        return {BASE_TYPE: "base", DLC_TYPE: "dlc"}.get(be32(h, 0x344), "other")
    except OSError:
        return "other"


def unpacked_folder(path):
    folder = os.path.dirname(path) if os.path.isfile(path) and os.path.basename(path).lower() == "default.xex" else \
        path if os.path.isdir(path) else None
    return os.path.abspath(folder) if folder and has_required(folder) else None


def base_package_in(path):
    """The path itself, or the one base package in that folder."""
    if not os.path.isdir(path):
        return path
    found = find_packages([path], "base")
    if len(found) > 1:
        fail_wrong("Several Boom Boom Rocket game packages were found in " + path + ". Choose one package file.")
    if not found:
        if find_packages([path], "dlc"):
            fail_wrong("That folder only holds the Boom Boom Rock Pack DLC. Choose the folder with the game package, or default.xex.")
        fail_wrong("No Boom Boom Rocket game package or default.xex was found in " + path + ".")
    return found[0]


def fail_wrong(message):
    raise WrongInput(message)


def import_game(resources, path):
    """Linux "--prepare": the Windows launcher's Prepare.cs. Imports the base
    game from a package, a folder holding it (with any Rock Pack DLC there) or an
    unpacked copy, with progress lines on stdout. Starts nothing, asks nothing."""
    global PROGRESS
    PROGRESS = (0.0, 0.0)
    progress(0, "Starting")
    if not os.path.exists(path):
        fail_wrong("Game not found: " + path)
    install = Install(resources)
    kind = package_kind(path)
    if kind == "dlc" and not os.path.isdir(path):
        fail_wrong("That is the Rock Pack DLC. Choose the base game package or default.xex.")
    dlc = []
    if kind != "unpacked" and os.path.isdir(path):
        progress(0, "Looking for your game package")
        dlc = find_packages([path], "dlc")
    share = 1.0 if not dlc else 0.8
    PROGRESS = (0.0, share)
    install.import_base(path)
    for i, package in enumerate(dlc):
        PROGRESS = (share + (1 - share) * i / len(dlc), (1 - share) / len(dlc))
        install.import_dlc(package)
    PROGRESS = (0.0, 1.0)
    if not install.prepare():
        fail("The install did not finish.")
    progress(1, "Game files ready")


def find_packages(folders, want="base"):
    """Packages of the wanted kind in the given folders, up to 4 levels down
    (Xbox content folders nest as 5841086A/000D0000/<file>). Bounded."""
    found, inspected = [], 0
    for top in folders:
        if not os.path.isdir(top):
            continue
        for current, dirs, files in os.walk(top):
            depth = os.path.relpath(current, top).count(os.sep) + (0 if current == top else 1)
            dirs[:] = [d for d in dirs if not d.startswith(".") and depth < 4]
            for name in files:
                inspected += 1
                if inspected > 4000:
                    return found
                path = os.path.join(current, name)
                if not os.path.islink(path) and package_kind(path) == want and path not in found:
                    found.append(path)
    return found


def main(argv):
    if len(argv) < 2:
        print(__doc__ or "", file=sys.stderr)
        return 2
    command, args = argv[1], argv[2:]
    try:
        if command == "status" and len(args) == 1:
            return 0 if Install(args[0]).ready() else 1
        if command == "prepare" and len(args) == 1:
            return 0 if Install(args[0]).prepare() else 1
        if command == "base" and len(args) == 2:
            Install(args[0]).import_base(args[1])
            return 0
        if command == "game" and len(args) == 2:
            try:
                import_game(args[0], args[1])
            except WrongInput as error:
                print("wrong-input game " + " ".join(str(error).split()), flush=True)
                raise
            return 0
        if command == "dlc" and len(args) == 2:
            Install(args[0]).import_dlc(args[1])
            return 0
        if command == "kind" and len(args) == 1:
            print(package_kind(args[0]))
            return 0
        if command == "find" and args:
            want = "base"
            if args[0] in ("--base", "--dlc"):
                want, args = args[0][2:], args[1:]
            for path in find_packages(args, want):
                print(path)
            return 0
        say("unknown command")
        return 2
    except ImportError_ as error:
        say(str(error))
        return 1
    except OSError as error:
        say(f"{error.strerror or error}: {error.filename or ''}".rstrip(": "))
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
