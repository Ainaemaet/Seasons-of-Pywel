"""Prepare seasonal NPC clothes from retained outfit choices and current game records."""
from collections import Counter, defaultdict
from dataclasses import dataclass
from pathlib import PurePosixPath
import re
import xml.etree.ElementTree as ET


LOOK = re.compile(r"character/appearance/3_npc/cd_npc_(north|south|desert)/"
                  r"cd_(nhm|nhw)_\1/(cd_\2_\1_[a-z0-9_]+\.app_xml)")
NAME = re.compile(r"[a-z0-9_]+", re.ASCII | re.IGNORECASE)
ARMOR_ITEM = re.compile(rb'\s*<Prefab\s+Name="([a-zA-Z0-9_]+)"\s*/>')
PREVIEW_ARMOR_ITEM = re.compile(rb'\s*<Prefab\s+Name="([a-zA-Z0-9_]+)"(?:\s+Preview="true")?\s*/>')
CHILD_BODIES = {"cd_phm_00_nude_40_6001", "phm_00_nude_40_6001"}


def _shape(body):
    match = re.search(r"_nude_([0-9]{2})_", body)
    return match[1] if match else None


@dataclass(frozen=True)
class Look:
    body: str
    armor: tuple
    before: bytes
    armor_block: bytes
    after: bytes

    @classmethod
    def read(cls, data, *, allow_preview=False):
        """Accept unambiguous appearance and armor blocks. Keep the rest byte exact."""
        try:
            root = ET.fromstring(data)
        except (ET.ParseError, ValueError):
            return None
        bodies = root.findall("Nude/Prefab")
        if (root.tag != "Appearance" or len(bodies) != 1 or len(root.findall("Armor")) != 1
                or data.count(b"<Armor>") != 1 or data.count(b"</Armor>") != 1):
            return None
        body = bodies[0].get("Name", "").lower()
        if not NAME.fullmatch(body):
            return None
        before, _, rest = data.partition(b"<Armor>")
        block, _, after = rest.partition(b"</Armor>")
        names = []
        pos = 0
        item = PREVIEW_ARMOR_ITEM if allow_preview else ARMOR_ITEM
        while match := item.match(block, pos):
            names.append(match[1].decode("ascii"))
            pos = match.end()
        if block[pos:].strip() or not names:
            return None
        return cls(body, tuple(names), before + b"<Armor>", block, b"</Armor>" + after)

    def without_last_part(self):
        # read() verified every byte in the block and accepted at least one tag.
        prefix, _, last = self.armor_block.rpartition(b"<Prefab")
        return self.before + prefix.rstrip() + last.partition(b"/>")[2] + self.after

    def with_cloak(self, name):
        garments = self.armor_block.rstrip()
        newline = b"\r\n" if b"\r\n" in self.before + self.armor_block else b"\n"
        tag = b'\t\t<Prefab Name="' + name.encode("ascii") + b'"/>'
        return self.before + garments + newline + tag + self.armor_block[len(garments):] + self.after


def read_learning(shown, excluded):
    """Read retained source names. Exclusions predating v2 were not visibility qualified."""
    def names(blob, require_v2):
        lines = blob.decode("utf-8-sig").splitlines()
        if require_v2 and (not lines or lines[0].strip() != "# v2"):
            return frozenset()
        return frozenset(line.strip().lower() for line in lines
                         if re.fullmatch(r"cd_(?:nhm|nhw)_north_[a-z0-9_]+\.app_xml", line.strip(), re.I))

    return names(shown, False), names(excluded, True)


def rig_index(paths):
    """Index all candidate paths, retaining ambiguities instead of picking the first."""
    rigs = defaultdict(set)
    for path in paths:
        if path.startswith("character/bin__/prefab/") and path.endswith(".prefab"):
            parts = path.split("/")
            if len(parts) >= 6:
                rigs[PurePosixPath(path).stem.lower()].add(tuple(parts[3:5]))
    return rigs


def _accessory(part):
    if "cloak" in part:
        return "cloak"
    if "_hel" in part:
        return "head"
    if "_hand" in part:
        return "hands"
    return ""


class Wardrobe:
    def __init__(self, current_looks, prefab_paths, shown=b"", excluded=b""):
        self.stock = current_looks
        self.shown, self.excluded = read_learning(shown, excluded)
        self.fits = rig_index(prefab_paths)
        self.donors = {}
        self.cloaks = defaultdict(set)
        self.looks = {}
        for path, data in current_looks.items():
            identity = LOOK.fullmatch(path)
            if not identity:
                continue
            look = Look.read(data)
            if not look:
                continue
            self.looks[path] = look
            region, sex, source = identity.groups()
            if region == "north":
                self.donors[source] = (sex, look)
            if region in ("north", "south") and _shape(look.body):
                self.cloaks[sex, _shape(look.body)].update(
                    n.lower() for n in look.armor if _accessory(n.lower()) == "cloak")
        self.variants = {}

    def _restore_child_cloak(self, season, path, accepted):
        """Reapply only the accepted cloak to the child's exact current stock garments."""
        identity = LOOK.fullmatch(path)
        base = self.looks.get(path)
        previous = Look.read(accepted)
        if (not identity or identity[1] == "north" or identity[2] != "nhm"
                or season not in ("winter", "spring", "autumn") or not base or not previous
                or base.body not in CHILD_BODIES or previous.body not in CHILD_BODIES
                or previous.armor[:-1] != base.armor):
            return None
        cloak = previous.armor[-1].lower()
        rigs = self.fits.get(cloak)
        if (not rigs or not rigs.issubset({("1_pc", "01_phm"), ("3_npc", "01_nhm")})
                or _accessory(cloak) != "cloak" or any(_accessory(n.lower()) == "cloak" for n in base.armor)):
            return None
        return base.with_cloak(previous.armor[-1])

    def qualify(self, season, path, source, candidate, *, accepted_child=None):
        identity = LOOK.fullmatch(path)
        if not identity or identity[1] == "north" or season not in ("winter", "spring", "autumn"):
            return "outside scope"
        base = self.looks.get(path)
        repaired = None
        if accepted_child is not None and base and base.body in CHILD_BODIES:
            repaired = self._restore_child_cloak(season, path, accepted_child)
            if repaired is not None:
                candidate = repaired
        outfit = Look.read(candidate)
        if (not base and outfit and path in self.stock and source == "cloak"
                and season in ("spring", "autumn")):
            # Retained cloak lists omit native Preview attributes. Only append to
            # the current list when all original parts, in order, still match.
            stock = Look.read(self.stock[path], allow_preview=True)
            if (stock and stock.body not in CHILD_BODIES and stock.armor == outfit.armor[:-1]
                    and not any(_accessory(n.lower()) == "cloak" for n in stock.armor)):
                base = stock
                candidate = stock.with_cloak(outfit.armor[-1])
        if not base or not outfit or (base.before, base.after) != (outfit.before, outfit.after):
            return "changed or unsupported stock appearance"
        old = tuple(n.lower() for n in base.armor)
        new = tuple(n.lower() for n in outfit.armor)
        sex = identity[2]
        child = sex == "nhm" and base.body in CHILD_BODIES
        cloaks = self.cloaks.get((sex, _shape(base.body)), ())
        # Some retained layered records emitted the entire native garment list
        # twice before appending a fitted cloak. Preserve each original slot.
        if (season == "winter" and source == "layered" and not child and new[:-1] == old + old
                and new[-1] in cloaks and not any(_accessory(part) == "cloak" for part in old)):
            candidate = base.with_cloak(outfit.armor[-1])
            new = old + (new[-1],)
        donor = self.donors.get(source)
        donor_parts = tuple(n.lower() for n in donor[1].armor) if donor else ()
        # Retained Winter outfits may append a cloak after the selected clothes.
        # Omit only that optional layer, then qualify the remaining look normally.
        if (season == "winter" and not child and _accessory(new[-1]) == "cloak"
                and new[-1] not in cloaks and new[-1] not in old and new.count(new[-1]) == 1
                and (source == "layered" or (donor and new[:-1] == donor_parts))):
            candidate = outfit.without_last_part()
            new = new[:-1]
        counts = Counter(new)
        added = counts - Counter(old)
        if not added or any(counts[part] > 1 for part in added):
            return "unchanged or repeated parts"
        npc_rig = ("3_npc", "01_nhm" if sex == "nhm" else "02_nhw")
        allowed = {npc_rig, ("1_pc", "01_phm" if sex == "nhm" else "02_phw")}
        for part in added:
            rigs = self.fits.get(part)
            if not rigs or not rigs.issubset(allowed) or ("_ub_" in part and rigs != {npc_rig}):
                return "unqualified prefab"
        if source == "cloak" or child or season != "winter":
            if (new[:-1] != old or _accessory(new[-1]) != "cloak"
                    or (repaired is None and new[-1] not in cloaks)):
                return "cloak fit unconfirmed"
        elif source == "layered":
            kept = tuple(n for n in old if _accessory(n) not in ("head", "hands"))
            dressed = tuple(n for n in new if _accessory(n) not in ("head", "hands"))
            added_cloak = bool(dressed) and dressed[:-1] == kept and dressed[-1] in cloaks
            if (dressed != kept and not added_cloak) or any(not _accessory(n) for n in added):
                return "original garments changed"
        else:
            if source in self.excluded:
                return "excluded donor"
            if not donor or donor[0] != sex or donor[1].body != base.body:
                return "donor body changed"
            if new != donor_parts and not (new[:-1] == donor_parts and _accessory(new[-1]) == "cloak"
                                            and new[-1] in cloaks):
                return "donor garments changed"
        key = path, season
        if key in self.variants and self.variants[key] != candidate:
            raise ValueError(f"Conflicting seasonal assignment for {key}")
        self.variants[key] = candidate
        return "qualified"

    def appearance(self, path, season):
        """A summer or unknown request takes the exact native appearance."""
        return self.variants.get((path, season), self.stock.get(path))


def retained_assignments(index, data):
    lines = index.decode("utf-8-sig").splitlines()
    if not lines or lines[0].split("|", 1)[0] != "npcgarb 7":
        raise ValueError("Unsupported retained wardrobe index")
    for line in lines[1:]:
        fields = line.split("|")
        if len(fields) not in (5, 7):
            raise ValueError("Malformed retained wardrobe row")
        season, path, offset, size, source = fields[:5]
        offset, size = int(offset), int(size)
        if offset < 0 or size <= 0 or offset + size > len(data):
            raise ValueError("Retained wardrobe entry outside data file")
        yield season, path, source.lower(), data[offset:offset + size]
