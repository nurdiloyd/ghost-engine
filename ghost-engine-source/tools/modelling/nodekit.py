"""What a process's node is handed and what it answers (combined-modelling.md, "Node types"; combine.py makes
the call).  It imports the standard library alone, so a script run by any method's program (the OpenCASCADE
Python, numpy's) may import it; the mesh helpers below the report (ReadMesh, Welded, Refined, WriteMesh) import
numpy when they are called, and Tessellated the OpenCASCADE Python too:

    import os, sys
    sys.path.insert(0, os.environ["MODELLING_TOOLS"])
    import nodekit

    asked = nodekit.Asked()
    base = asked.inputs["base"]          a mesh, a solid or an image is its file's path (a list where several)
    deep = asked.inputs["deep_mm"]       a value is the value, as the recipe set it or a wire brought it
    ...                                  make each output, a mesh in metres, up +Z, its front +Y
    ...                                  write it to asked.out["out"]: a mesh a glTF binary, values a JSON file
    nodekit.Report(asked)                its unit, metres, and anything else worth telling

An input the node was not given (one its type calls optional) is not in asked.inputs: asked.Input(name, default)
answers the default.  asked.size is the object's size in metres, and asked.node the node's id.  asked.wired says
what each mesh, solid or image input is wired from, a list an input: {"node", "output"}, and "part", the object's
name, when that node is a set's part.
"""
import json
import os
import sys


class Call:
    def __init__(self, request):
        self.node = request.get("node")
        self.type = request.get("type")
        self.inputs = request.get("in", {})
        self.out = request.get("out", {})
        self.wired = request.get("wired", {})
        self.size = request.get("size")
        self.report = request.get("report")

    def Input(self, name, default=None):
        return self.inputs.get(name, default)


def Asked(argv=None):
    """The call's request, as combine.py wrote it: `-- --request <file>`."""
    words = list(sys.argv if argv is None else argv)
    words = words[words.index("--") + 1:] if "--" in words else []
    if len(words) != 2 or words[0] != "--request":
        raise SystemExit("a node is called with -- --request <file> (combine.py)")
    with open(words[1], encoding="utf-8") as file:
        return Call(json.load(file))


def Report(asked, unit="m", **more):
    """The node's report: its unit (metres), and what else it wants told."""
    told = {"unit": unit}
    told.update(more)
    os.makedirs(os.path.dirname(os.path.abspath(asked.report)), exist_ok=True)
    with open(asked.report, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(told, indent=1) + "\n")
    return told


def WriteValues(path, value):
    """An output that is values, or one value: a JSON file."""
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(value, indent=1) + "\n")


# ---- a part read and written without Blender (numpy; a script in Blender exports as Blender does)
GLB, JSON_CHUNK, BINARY_CHUNK = 0x46546C67, 0x4E4F534A, 0x004E4942
COMPONENTS = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
WIDTHS = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def ReadMesh(path):
    """A part's points (metres, up +Z, front +Y: a glTF's up is +Y, turned back here) and its triangles, each
    three indices into them, every mesh of the file in the place its node gives it.  The points are as the file
    has them: one of the model's points may be written more than once (Welded joins them)."""
    import struct

    import numpy
    with open(path, "rb") as file:
        data = file.read()
    magic, _, _ = struct.unpack_from("<III", data, 0)
    if magic != GLB:
        raise SystemExit("{0} is not a glTF binary (.glb)".format(path))
    said, binary, offset = None, b"", 12
    while offset < len(data):
        length, kind = struct.unpack_from("<II", data, offset)
        chunk = data[offset + 8:offset + 8 + length]
        if kind == JSON_CHUNK:
            said = json.loads(chunk.decode("utf-8"))
        elif kind == BINARY_CHUNK:
            binary = chunk
        offset += 8 + length + (-length) % 4

    def Values(index):
        accessor = said["accessors"][index]
        view = said["bufferViews"][accessor["bufferView"]]
        kind = numpy.dtype(COMPONENTS[accessor["componentType"]])
        width = WIDTHS[accessor["type"]]
        start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
        stride = view.get("byteStride", 0) or kind.itemsize * width
        if stride == kind.itemsize * width:
            count = accessor["count"] * width
            return numpy.frombuffer(binary, dtype=kind, count=count, offset=start).reshape(-1, width)
        # Its values lie among another's, a row every `stride` bytes.
        span = (accessor["count"] - 1) * stride + kind.itemsize * width
        rows = numpy.frombuffer(binary, dtype=numpy.uint8, count=span, offset=start)
        picked = numpy.arange(accessor["count"])[:, None] * stride + numpy.arange(kind.itemsize * width)[None, :]
        return numpy.frombuffer(rows[picked].tobytes(), dtype=kind).reshape(-1, width)

    def Matrix(node):
        if "matrix" in node:
            return numpy.array(node["matrix"], dtype=float).reshape(4, 4).T
        matrix = numpy.eye(4)
        x, y, z, w = node.get("rotation", [0.0, 0.0, 0.0, 1.0])
        matrix[:3, :3] = [[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                          [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                          [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]]
        matrix[:3, :3] *= numpy.array(node.get("scale", [1.0, 1.0, 1.0]))[None, :]
        matrix[:3, 3] = node.get("translation", [0.0, 0.0, 0.0])
        return matrix

    points, triangles, count = [], [], 0

    def Walk(index, above):
        nonlocal count
        node = said["nodes"][index]
        matrix = above @ Matrix(node)
        if "mesh" in node:
            for primitive in said["meshes"][node["mesh"]]["primitives"]:
                if primitive.get("mode", 4) != 4:
                    continue
                own = Values(primitive["attributes"]["POSITION"]).astype(float)
                own = own @ matrix[:3, :3].T + matrix[:3, 3]
                corners = (Values(primitive["indices"]).astype(numpy.int64).reshape(-1, 3) if "indices" in primitive
                           else numpy.arange(len(own), dtype=numpy.int64).reshape(-1, 3))
                points.append(own)
                triangles.append(corners + count)
                count += len(own)
        for child in node.get("children", []):
            Walk(child, matrix)

    scene = said["scenes"][said.get("scene", 0)]
    for index in scene["nodes"]:
        Walk(index, numpy.eye(4))
    if not points:
        return numpy.zeros((0, 3)), numpy.zeros((0, 3), dtype=numpy.int64)
    points = numpy.concatenate(points)
    # A glTF's (x, y up, z towards the viewer) is the part's (x, -z, y).
    return numpy.stack([points[:, 0], -points[:, 2], points[:, 1]], axis=1), numpy.concatenate(triangles)


def Welded(points, triangles, nearer=1.0e-6):
    """The points that coincide (nearer than `nearer`, metres) made one, and the triangles a point left flat taken
    out: a file writes a point once for every seam it lies on."""
    import numpy
    points = numpy.asarray(points, dtype=float)
    keys = numpy.round((points - points.min(axis=0)) / nearer).astype(numpy.int64)
    _, first, index = numpy.unique(keys, axis=0, return_index=True, return_inverse=True)
    corners = index.reshape(-1)[numpy.asarray(triangles, dtype=numpy.int64)]
    whole = (corners[:, 0] != corners[:, 1]) & (corners[:, 1] != corners[:, 2]) & (corners[:, 2] != corners[:, 0])
    return points[first], corners[whole]


def Refined(points, triangles, longest):
    """The triangles cut until none has an edge longer than `longest` (metres): every edge that is, halved at its
    middle, round after round, a triangle cut in two, three or four by how many of its edges were.  The skin is
    where it was (a new point lies on its edge) and stays closed (an edge is halved for both its faces).  A solid's
    mesher lays long thin triangles along a sweep; cut out of a fine skin and evened there (the edge "band"), they
    want the skin's own fineness."""
    import numpy
    points = numpy.asarray(points, dtype=float)
    triangles = numpy.asarray(triangles, dtype=numpy.int64)
    for _ in range(40):
        ends = numpy.concatenate([triangles[:, [0, 1]], triangles[:, [1, 2]], triangles[:, [2, 0]]])
        ends.sort(axis=1)
        edges, of_corner = numpy.unique(ends, axis=0, return_inverse=True)
        long = numpy.linalg.norm(points[edges[:, 0]] - points[edges[:, 1]], axis=1) > longest
        if not long.any():
            break
        middle = numpy.full(len(edges), -1, dtype=numpy.int64)
        middle[long] = len(points) + numpy.arange(int(long.sum()))
        points = numpy.concatenate([points, 0.5 * (points[edges[long, 0]] + points[edges[long, 1]])])
        # Each triangle's edges 01, 12 and 20: the new point at its middle, or -1.
        halved = middle[of_corner.reshape(-1).reshape(3, -1).T]
        made = [triangles[(halved < 0).all(axis=1)]]
        for turn in range(3):                                    # the triangle read from each corner in turn
            one, two, three = triangles[:, turn], triangles[:, (turn + 1) % 3], triangles[:, (turn + 2) % 3]
            first, second, third = halved[:, turn], halved[:, (turn + 1) % 3], halved[:, (turn + 2) % 3]
            only = (first >= 0) & (second < 0) & (third < 0)     # one edge, the one after this corner
            made += [numpy.stack([one[only], first[only], three[only]], axis=1),
                     numpy.stack([first[only], two[only], three[only]], axis=1)]
            pair = (first >= 0) & (second >= 0) & (third < 0)    # two edges, meeting at the next corner
            made += [numpy.stack([first[pair], two[pair], second[pair]], axis=1),
                     numpy.stack([one[pair], first[pair], second[pair]], axis=1),
                     numpy.stack([one[pair], second[pair], three[pair]], axis=1)]
            if turn == 0:
                every = (first >= 0) & (second >= 0) & (third >= 0)
                made += [numpy.stack([one[every], first[every], third[every]], axis=1),
                         numpy.stack([first[every], two[every], second[every]], axis=1),
                         numpy.stack([third[every], second[every], three[every]], axis=1),
                         numpy.stack([first[every], second[every], third[every]], axis=1)]
        triangles = numpy.concatenate(made)
    return points, triangles


def WriteMesh(path, points, triangles):
    """A part written as a glTF binary: its points in metres, up +Z, front +Y, its triangles' corners counted
    anticlockwise seen from outside."""
    import struct

    import numpy
    points = numpy.asarray(points, dtype=float)
    turned = numpy.stack([points[:, 0], points[:, 2], -points[:, 1]], axis=1).astype("<f4")
    corners = numpy.asarray(triangles, dtype="<u4").reshape(-1)
    binary = turned.tobytes() + corners.tobytes()
    said = {"asset": {"version": "2.0", "generator": "Ghost Engine nodekit"}, "scene": 0, "scenes": [{"nodes": [0]}],
            "nodes": [{"mesh": 0, "name": os.path.splitext(os.path.basename(path))[0]}],
            "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "mode": 4}]}],
            "buffers": [{"byteLength": len(binary)}],
            "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": turned.nbytes, "target": 34962},
                            {"buffer": 0, "byteOffset": turned.nbytes, "byteLength": corners.nbytes, "target": 34963}],
            "accessors": [{"bufferView": 0, "componentType": 5126, "count": len(turned), "type": "VEC3",
                           "min": [float(value) for value in turned.min(axis=0)],
                           "max": [float(value) for value in turned.max(axis=0)]},
                          {"bufferView": 1, "componentType": 5125, "count": len(corners), "type": "SCALAR"}]}
    words = json.dumps(said, separators=(",", ":")).encode("utf-8")
    words += b" " * ((-len(words)) % 4)
    binary += b"\0" * ((-len(binary)) % 4)
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "wb") as file:
        file.write(struct.pack("<III", GLB, 2, 12 + 8 + len(words) + 8 + len(binary)))
        file.write(struct.pack("<II", len(words), JSON_CHUNK) + words)
        file.write(struct.pack("<II", len(binary), BINARY_CHUNK) + binary)


def Tessellated(shape, deflection=0.0001, angle=0.3):
    """An OpenCASCADE shape (OCP) as points and triangles, its faces' meshes welded into one: `deflection` is how
    far, in the shape's own unit, a triangle may lie from the surface, `angle` (radians) how far two neighbours may
    turn.  A fillet valid by OpenCASCADE's own check may still not triangulate: the part's closedness is measured
    when the parts are applied."""
    import numpy
    from OCP.BRep import BRep_Tool
    from OCP.BRepMesh import BRepMesh_IncrementalMesh
    from OCP.TopAbs import TopAbs_FACE, TopAbs_REVERSED
    from OCP.TopExp import TopExp_Explorer
    from OCP.TopLoc import TopLoc_Location
    from OCP.TopoDS import TopoDS
    BRepMesh_IncrementalMesh(shape, deflection, False, angle, True)
    points, triangles, count = [], [], 0
    explorer = TopExp_Explorer(shape, TopAbs_FACE)
    while explorer.More():
        face = (getattr(TopoDS, "Face_s", None) or TopoDS.Face)(explorer.Current())     # OCP 7's name, or 8's
        location = TopLoc_Location()
        mesh = BRep_Tool.Triangulation_s(face, location)
        explorer.Next()
        if mesh is None:
            continue
        moved = location.Transformation()
        own = []
        for index in range(1, mesh.NbNodes() + 1):
            point = mesh.Node(index).Transformed(moved)
            own.append((point.X(), point.Y(), point.Z()))
        corners = []
        for index in range(1, mesh.NbTriangles() + 1):
            triangle = mesh.Triangle(index)
            one, two, three = triangle.Value(1), triangle.Value(2), triangle.Value(3)
            corners.append((one, three, two) if face.Orientation() == TopAbs_REVERSED else (one, two, three))
        points.append(numpy.array(own, dtype=float))
        triangles.append(numpy.array(corners, dtype=numpy.int64) - 1 + count)
        count += len(own)
    if not points:
        return numpy.zeros((0, 3)), numpy.zeros((0, 3), dtype=numpy.int64)
    return Welded(numpy.concatenate(points), numpy.concatenate(triangles), nearer=deflection * 1.0e-3)
