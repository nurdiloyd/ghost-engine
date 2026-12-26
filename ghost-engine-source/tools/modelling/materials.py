"""A project's material library and a model held to it (materials.md M1, Sands' D270, G120 b).

A project may keep a library of named materials (modelling.json's "materials", a JSON file of its own): each with
its metallic, exactly 0 or 1, the range its roughness may move in, its base colour's linear luminance, and whether
it has a clear coat, a sheen, a see-through and a glow.  A model's parts name a material for each of their glTF
materials in its extras ({"material": "rubber"}), never numbers; the build and the game's model read each one back here
and refuse what is named nowhere in the library or is off its numbers:

- every glTF material names a material of the library;
- its metallic, the factor times the ORM map's blue where its triangles lie, is the material's (or its chips' where
  the wear shows another through it) for `share` of what is read, within `metallic`;
- its roughness, the factor times the map's green, inside the material's range (or its chips'), within
  `roughness`, for `share` of it;
- its base colour's linear luminance, the factor times the colour map, inside the material's albedo for
  `albedoShare` of it (dust and decals lie on the rest);
- its coat (KHR_materials_clearcoat), sheen (KHR_materials_sheen, its weight the most of its colour, as glTF has
  no weight of its own) and see-through (KHR_materials_transmission) as the material says, within `factor`; and a glow (its emissive) where the material's "glow" is "required", none
  where it is "none" (the default), either where "allowed". Its "glowStrength", how bright the glow is, is the
  project's kit's to lay on (Sands' library.py) and is not read back here: glTF writes a glow's colour and its
  strength as one. A library changed after a build is held again by checking the model against it as it is now
  (core's MaterialProblems): an edit to what the model does not use leaves it as it was.

The library's own form:

    {"tolerance": {"share": 0.95, "albedoShare": 0.9, "roughness": 0.05, "metallic": 0.1, "factor": 0.05},
     "materials": {"rubber": {"metallic": 0, "roughness": [0.78, 0.95], "albedo": [0.008, 0.1], "coat": null,
                              "sheen": {"weight": 0.35, "roughness": 0.5}},
                   "painted-metal": {"metallic": 0, "roughness": [0.3, 0.5], "albedo": [0.02, 0.8],
                                     "coat": {"weight": 0.5, "roughness": 0.15}, "chips": "bare-steel"}, ...}}

    python materials.py <model.glb> [--library <materials.json>]    what is read, and the problems, as JSON

Pillow reads the maps; nothing else is needed but Python.
"""
import argparse
import hashlib
import io
import json
import os
import random
import struct
import sys

TOLERANCE = {"share": 0.95, "albedoShare": 0.9, "roughness": 0.05, "metallic": 0.1, "factor": 0.05}
GLOWS = ("none", "required", "allowed")
# How many triangles of a material are read at most: their corners and middles.
MOST_TRIANGLES = 4000

COMPONENTS = {5120: ("b", 1), 5121: ("B", 1), 5122: ("h", 2), 5123: ("H", 2), 5125: ("I", 4), 5126: ("f", 4)}
WIDTHS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}


class LibraryError(Exception):
    pass


def Library(path):
    """The library's materials and tolerance, checked: every material's metallic 0 or 1, its ranges in order."""
    try:
        with open(path, encoding="utf-8") as file:
            data = json.load(file)
    except (OSError, ValueError) as error:
        raise LibraryError("the material library {0} cannot be read: {1}".format(path, error))
    found = data.get("materials")
    if not isinstance(found, dict) or not found:
        raise LibraryError("the material library {0} names no materials".format(path))
    tolerance = dict(TOLERANCE)
    tolerance.update(data.get("tolerance", {}))
    for name, own in found.items():
        where = "the library's '{0}'".format(name)
        if own.get("metallic") not in (0, 1):
            raise LibraryError("{0}: metallic is 0 or 1, not {1}".format(where, own.get("metallic")))
        for key in ("roughness", "albedo"):
            pair = own.get(key)
            if not (isinstance(pair, list) and len(pair) == 2 and 0.0 <= pair[0] <= pair[1] <= 1.0):
                raise LibraryError("{0}: {1} is [least, most] between 0 and 1, not {2}".format(where, key, pair))
        if own.get("chips") is not None and own["chips"] not in found:
            raise LibraryError("{0}: its chips name no material, '{1}'".format(where, own["chips"]))
        if own.get("glow", "none") not in GLOWS:
            raise LibraryError("{0}: glow is one of {1}".format(where, ", ".join(GLOWS)))
        strength = own.get("glowStrength")
        if strength is not None and not (isinstance(strength, (int, float)) and strength >= 0):
            raise LibraryError("{0}: glowStrength is a number, 0 or more, not {1}".format(where, strength))
        for key, fields in (("coat", ("weight", "roughness")), ("sheen", ("weight", "roughness")),
                            ("transmission", ("weight", "ior"))):
            said = own.get(key)
            if said is not None and not (isinstance(said, dict) and all(field in said for field in fields)):
                raise LibraryError("{0}: {1} is null or {{{2}}}".format(where, key, ", ".join(fields)))
    return {"materials": found, "tolerance": tolerance, "hash": Hash(path)}


def Hash(path):
    """The library's SHA-1, its line endings not counted: what a model was judged against."""
    with open(path, "rb") as file:
        return hashlib.sha1(file.read().replace(b"\r\n", b"\n")).hexdigest()


# ---- the glTF read: its JSON, its buffer, its accessors and its images
class Model:
    def __init__(self, path):
        self.path = path
        with open(path, "rb") as file:
            data = file.read()
        if data[:4] != b"glTF":
            raise LibraryError("{0} is not a binary glTF".format(path))
        length = struct.unpack_from("<I", data, 12)[0]
        self.json = json.loads(data[20:20 + length].decode("utf-8"))
        self.binary = b""
        at = 20 + length
        if at + 8 <= len(data):
            size, kind = struct.unpack_from("<II", data, at)
            if kind == 0x004E4942:
                self.binary = data[at + 8:at + 8 + size]
        self.images = {}

    def BufferView(self, index):
        view = self.json["bufferViews"][index]
        buffer = self.json["buffers"][view["buffer"]]
        if "uri" in buffer:
            with open(os.path.join(os.path.dirname(self.path), buffer["uri"]), "rb") as file:
                whole = file.read()
        else:
            whole = self.binary
        start = view.get("byteOffset", 0)
        return whole[start:start + view["byteLength"]], view.get("byteStride")

    def Accessor(self, index):
        """An accessor's elements as tuples of numbers (normalized integers read as 0 to 1)."""
        accessor = self.json["accessors"][index]
        letter, size = COMPONENTS[accessor["componentType"]]
        width = WIDTHS[accessor["type"]]
        data, stride = self.BufferView(accessor["bufferView"])
        stride = stride or size * width
        offset = accessor.get("byteOffset", 0)
        form = "<" + letter * width
        scale = None
        if accessor.get("normalized"):
            scale = float((1 << (8 * size - (1 if letter.islower() else 0))) - 1)
        out = []
        for element in range(accessor["count"]):
            values = struct.unpack_from(form, data, offset + element * stride)
            out.append(tuple(value / scale for value in values) if scale else values)
        return out

    def Image(self, texture):
        """A texture's image (Pillow, RGB), read once."""
        source = self.json["textures"][texture["index"]]["source"]
        if source not in self.images:
            from PIL import Image
            image = self.json["images"][source]
            if "bufferView" in image:
                data, _ = self.BufferView(image["bufferView"])
                picture = Image.open(io.BytesIO(data))
            else:
                picture = Image.open(os.path.join(os.path.dirname(self.path), image["uri"]))
            picture = picture.convert("RGB")
            self.images[source] = (picture.load(), picture.size)
        return self.images[source]

    def Points(self, material):
        """Where a material's triangles lie in each texture set: each read triangle's corners and middle, as
        (set, u, v), at most MOST_TRIANGLES triangles, chosen the same way each time."""
        points = []
        for mesh in self.json.get("meshes", []):
            for primitive in mesh.get("primitives", []):
                if primitive.get("material") != material or primitive.get("mode", 4) != 4:
                    continue
                coordinates = {}
                for key, index in primitive["attributes"].items():
                    if key.startswith("TEXCOORD_"):
                        coordinates[int(key.split("_")[1])] = self.Accessor(index)
                if not coordinates:
                    continue
                if "indices" in primitive:
                    corners = [value[0] for value in self.Accessor(primitive["indices"])]
                else:
                    corners = list(range(len(next(iter(coordinates.values())))))
                triangles = [corners[at:at + 3] for at in range(0, len(corners) - 2, 3)]
                if len(triangles) > MOST_TRIANGLES:
                    triangles = random.Random(len(triangles)).sample(triangles, MOST_TRIANGLES)
                for which, uvs in coordinates.items():
                    for triangle in triangles:
                        corner_uvs = [uvs[corner] for corner in triangle]
                        middle = (sum(uv[0] for uv in corner_uvs) / 3.0, sum(uv[1] for uv in corner_uvs) / 3.0)
                        for uv in corner_uvs + [middle]:
                            points.append((which, uv[0], uv[1]))
        return points


def Read(model, texture, points):
    """A texture's texels at the points of its set (nearest, repeated): [(r, g, b) 0 to 1], or None for none."""
    if texture is None:
        return None
    pixels, (width, height) = model.Image(texture)
    which = texture.get("texCoord", 0)
    out = []
    for at, u, v in points:
        if at != which:
            continue
        x = int((u % 1.0) * width) % width
        y = int((v % 1.0) * height) % height
        texel = pixels[x, y]
        out.append((texel[0] / 255.0, texel[1] / 255.0, texel[2] / 255.0))
    return out


def Linear(channel):
    return channel / 12.92 if channel <= 0.04045 else ((channel + 0.055) / 1.055) ** 2.4


def Share(values, test):
    return sum(1 for value in values if test(value)) / float(len(values)) if values else 1.0


def Spread(values):
    """The least, the tenth, the middle, the ninetieth and the most of what was read, to two places."""
    if not values:
        return []
    ordered = sorted(values)
    pick = lambda share: ordered[min(len(ordered) - 1, int(share * len(ordered)))]
    return [round(pick(share), 2) for share in (0.0, 0.1, 0.5, 0.9, 1.0)]


def Check(path, library):
    """A model's materials against the library (Library()): what was read of each, and the problems."""
    model = Model(path)
    materials = library["materials"]
    tolerance = library["tolerance"]
    read = {}
    problems = []
    for index, gltf in enumerate(model.json.get("materials", [])):
        label = gltf.get("name", "material {0}".format(index))
        name = (gltf.get("extras") or {}).get("material")
        if name is None:
            problems.append("{0} names no library material".format(label))
            continue
        own = materials.get(name)
        if own is None:
            problems.append("{0} names '{1}', which is not in the library".format(label, name))
            continue
        chips = materials.get(own.get("chips")) if own.get("chips") else None
        points = model.Points(index)
        pbr = gltf.get("pbrMetallicRoughness", {})
        orm = Read(model, pbr.get("metallicRoughnessTexture"), points)
        colour = Read(model, pbr.get("baseColorTexture"), points)
        metal_factor = pbr.get("metallicFactor", 1.0)
        rough_factor = pbr.get("roughnessFactor", 1.0)
        metals = [metal_factor * texel[2] for texel in orm] if orm is not None else [metal_factor]
        roughs = [rough_factor * texel[1] for texel in orm] if orm is not None else [rough_factor]
        base = pbr.get("baseColorFactor", [1.0, 1.0, 1.0, 1.0])
        if colour is not None:
            lights = [0.2126 * base[0] * Linear(c[0]) + 0.7152 * base[1] * Linear(c[1]) + 0.0722 * base[2] * Linear(c[2])
                      for c in colour]
        else:
            lights = [0.2126 * base[0] + 0.7152 * base[1] + 0.0722 * base[2]]
        allowed_metals = [own["metallic"]] + ([chips["metallic"]] if chips else [])
        ranges = [own["roughness"]] + ([chips["roughness"]] if chips else [])
        metal_share = Share(metals, lambda value: any(abs(value - allowed) <= tolerance["metallic"]
                                                      for allowed in allowed_metals))
        rough_share = Share(roughs, lambda value: any(low - tolerance["roughness"] <= value <= high + tolerance["roughness"]
                                                      for low, high in ranges))
        albedo_ranges = [own["albedo"]] + ([chips["albedo"]] if chips else [])
        albedo_share = Share(lights, lambda value: any(low - 0.005 <= value <= high + 0.005 for low, high in albedo_ranges))
        extensions = gltf.get("extensions", {})
        found = {"material": name, "samples": len(metals), "metallic": Spread(metals), "roughness": Spread(roughs),
                 "albedo": Spread(lights), "shares": {"metallic": round(metal_share, 3),
                                                      "roughness": round(rough_share, 3),
                                                      "albedo": round(albedo_share, 3)}}
        read[label] = found
        where = "{0} ({1})".format(label, name)
        if metal_share < tolerance["share"]:
            problems.append("{0}: metallic {1} where the library says {2}, {3:.0%} of it".format(
                where, Spread(metals), " or ".join(str(value) for value in allowed_metals), metal_share))
        if rough_share < tolerance["share"]:
            problems.append("{0}: roughness {1} outside {2}, {3:.0%} inside".format(
                where, Spread(roughs), " or ".join(str(value) for value in ranges), rough_share))
        if albedo_share < tolerance["albedoShare"]:
            problems.append("{0}: base colour's luminance {1} outside {2}, {3:.0%} inside".format(
                where, Spread(lights), own["albedo"], albedo_share))
        for key, extension, fields in (
                ("coat", "KHR_materials_clearcoat", (("weight", "clearcoatFactor", 0.0),
                                                     ("roughness", "clearcoatRoughnessFactor", 0.0))),
                ("sheen", "KHR_materials_sheen", (("weight", "sheenColorFactor", [0.0, 0.0, 0.0]),
                                                  ("roughness", "sheenRoughnessFactor", 0.0))),
                ("transmission", "KHR_materials_transmission", (("weight", "transmissionFactor", 0.0),))):
            said = own.get(key)
            has = extension in extensions
            if said is None:
                if has:
                    given = extensions[extension]
                    amount = max(given.get("sheenColorFactor", [0.0, 0.0, 0.0])) if key == "sheen" else \
                        given.get(fields[0][1], fields[0][2])
                    if amount > tolerance["factor"]:
                        problems.append("{0} has a {1} ({2}) the library does not give it".format(
                            where, key, extension))
                continue
            if not has:
                problems.append("{0} has no {1} ({2}), which the library gives it".format(where, key, extension))
                continue
            for field_key, field, default in fields:
                value = extensions[extension].get(field, default)
                if field == "sheenColorFactor":
                    value = max(value)
                if abs(value - said[field_key]) > tolerance["factor"]:
                    problems.append("{0}: its {1}'s {2} is {3}, the library's {4}".format(
                        where, key, field_key, round(value, 3), said[field_key]))
        glow = own.get("glow", "none")
        lit = max(gltf.get("emissiveFactor", [0.0, 0.0, 0.0])) > 0.0
        if glow == "none" and lit:
            problems.append("{0} glows, which the library does not let it".format(where))
        if glow == "required" and not lit:
            problems.append("{0} does not glow, which the library asks of it".format(where))
    return {"library": library["hash"], "read": read, "problems": problems}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("model")
    parser.add_argument("--library", help="the library (else the project's modelling.json's \"materials\")")
    options = parser.parse_args()
    path = options.library
    if not path:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import project
        path = project.MaterialsPath()
        if not path:
            raise SystemExit("the project's modelling.json names no \"materials\"")
    print(json.dumps(Check(options.model, Library(path)), indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
