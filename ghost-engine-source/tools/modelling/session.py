"""A recipe's Blender nodes built live in one file (combined-modelling.md D19, "The run"), run by Blender in the
background:

    blender -b --factory-startup --python session.py -- <session.json>

The request (combine.py writes it) names the session's nodes in the recipe's order, each with its type's script
and, for every input, what it asks and where it comes from (a node of this session, a file, or a value); the
outputs to write out as files; the model to write, when this session writes it; and where the answers go.

A mesh is held as a collection named for its node (for an output that is not the node's first, "<node>.<output>"):
the objects in it, each where it stands, are the mesh.  A node that reads a mesh reads that collection, in a
modifier of nodes on an object of its own, so the file stays live: move an object of a `place`, change a number
on a modifier, and everything downstream follows (D2).  A value (a place a `fit` found, a `where`) is reckoned
once, as the session is built.

A type's script is a module beside its definition with

    def Build(node, kit):

node is the call (Call below: its id, its inputs, and where its outputs go) and kit this module: the trees'
helpers (Tree, Node, Math, Taken, Scaled, Faded, Whole, Give), what is measured of a mesh (Box, Points,
GeometryOf, Facts), Refuse, and placing.

A mesh from a file is imported as Blender imports the game's glTF (up is +Z), its meshes joined into one object
and its points welded where they coincide, and refused when it cannot be this object's (placing.Unfit); an input
its type calls closed is refused when it is not one closed skin.  Refused, the sentence is written and nothing
else is.

A node the request gives a "picture" has its first mesh rendered there as it is built, and each of the request's
"pictures" is a mesh that lies as a file, rendered the same (Pictured): clay, seen from in front, to the right and
above, framed to its own box.  The editor's graph shows them in the nodes' boxes (combined-modelling.md G4).

The model is the mesh the request names, its dropped slivers mended, written as the build's check model with
its stats (triangles, faces, the box and how far its size is from the object's, whether it is closed and how
many pieces); it is refused when it stands outside the object's size (placing.Outside).  A model that is a file
is measured, and combine.py copies it.
"""
import importlib.util
import json
import math
import os
import sys
import time

import bmesh
import bpy
import numpy
from mathutils import Matrix, Vector

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import placing  # noqa: E402

WELD = 1.0e-6          # metres: points nearer than this are one point (an exporter splits a point at every seam)
CREASE = math.radians(40.0)            # two faces that turn more than this at their edge are shaded apart
SLIVER_HOLE = 8                        # sides: a hole in the booleans' skin of at most this many is a dropped sliver
SHAPES = ("mesh", "solid", "image")
PICTURES = "pictures"                  # the scene a node's picture is rendered in
PICTURE_SIDE = 256                     # pixels: a node's picture is a square this wide
PICTURE_FROM = (0.45, 1.0, 0.35)       # where a picture is seen from: in front (+Y), to the right and above
PICTURE_CLAY = "clay_brown.exr"        # Blender's own matcap

STATE = {"made": {}, "files": {}, "facts": {}, "size": None}


class Refused(Exception):
    pass


def Refuse(text):
    """The graph cannot be built as it is wired: the sentence is the answer, and nothing is written."""
    raise Refused(text)


class Mesh:
    """A mesh as the session holds it: a collection, whose objects where they stand are the mesh."""

    def __init__(self, name):
        self.name = name
        self.collection = bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(self.collection)

    def Object(self, name=None, tree=None):
        """An object of the mesh, empty until its modifier fills it.  Answers it, and its modifier if it has one."""
        thing = bpy.data.objects.new(name or self.name, bpy.data.meshes.new(name or self.name))
        self.collection.objects.link(thing)
        modifier = None
        if tree is not None:
            modifier = thing.modifiers.new(self.name, "NODES")
            modifier.node_group = tree
        return thing, modifier


class Call:
    """A node as its type's script is handed it."""

    def __init__(self, said, inputs, size):
        self.id, self.type, self.inputs, self.size = said["id"], said["type"], inputs, size
        self.outputs = said["out"]
        self.meshes, self.values, self.told = {}, {}, {}

    def Input(self, name, default=None):
        return self.inputs.get(name, default)

    def Mesh(self, port=None):
        """The output's mesh, made when first asked for: the node's first output when none is named."""
        port = port or next(iter(self.outputs))
        if port not in self.meshes:
            first = port == next(iter(self.outputs))
            self.meshes[port] = Mesh(self.id if first else "{0}.{1}".format(self.id, port))
        return self.meshes[port]

    def Object(self, tree=None, port=None, name=None):
        return self.Mesh(port).Object(name, tree)

    def Value(self, port, value):
        self.values[port] = value

    def Tell(self, **more):
        self.told.update(more)


# ---- a mesh read and measured
def Imported(path, name):
    """A file's mesh as one object: its meshes as the file places them, joined, the points that coincide made
    one, its materials kept."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    made = [thing for thing in bpy.data.objects if thing not in before]
    bpy.context.view_layer.update()
    meshes = [thing for thing in made if thing.type == "MESH"]
    materials = []
    for thing in meshes:
        materials += [material for material in thing.data.materials if material and material not in materials]
    work = bmesh.new()
    for thing in meshes:
        copy = thing.data.copy()
        copy.transform(thing.matrix_world)
        already = len(work.faces)
        work.from_mesh(copy)
        if materials:
            slots = [materials.index(material) if material else 0 for material in thing.data.materials] or [0]
            work.faces.ensure_lookup_table()
            for face in work.faces[already:]:
                face.material_index = slots[min(face.material_index, len(slots) - 1)]
        bpy.data.meshes.remove(copy)
    bmesh.ops.remove_doubles(work, verts=work.verts, dist=WELD)
    mesh = bpy.data.meshes.new(name)
    work.to_mesh(mesh)
    work.free()
    for material in materials:
        mesh.materials.append(material)
    old = [thing.data for thing in meshes]
    for thing in made:
        bpy.data.objects.remove(thing)
    for data in old:
        if data.users == 0:
            bpy.data.meshes.remove(data)
    mesh.shade_smooth()
    return bpy.data.objects.new(name, mesh)


def Geometry(pieces):
    """Meshes' points in the scene's frame (pieces: each a mesh and the matrix that places it), their triangles as
    indices into them, and their faces counted."""
    points, triangles, offset = [], [], 0
    faces = {"quads": 0, "tri_faces": 0, "ngons": 0}
    for mesh, placed in pieces:
        local = numpy.empty(len(mesh.vertices) * 3, dtype=numpy.float32)
        mesh.vertices.foreach_get("co", local)
        matrix = numpy.array(placed, dtype=numpy.float64)
        points.append(local.reshape(-1, 3).astype(numpy.float64) @ matrix[:3, :3].T + matrix[:3, 3])
        mesh.calc_loop_triangles()
        corners = numpy.empty(len(mesh.loop_triangles) * 3, dtype=numpy.int32)
        mesh.loop_triangles.foreach_get("vertices", corners)
        triangles.append(corners.reshape(-1, 3).astype(numpy.int64) + offset)
        offset += len(mesh.vertices)
        sides = numpy.empty(len(mesh.polygons), dtype=numpy.int32)
        mesh.polygons.foreach_get("loop_total", sides)
        faces["tri_faces"] += int((sides == 3).sum())
        faces["quads"] += int((sides == 4).sum())
        faces["ngons"] += int((sides > 4).sum())
    if not points:
        return numpy.zeros((0, 3)), numpy.zeros((0, 3), dtype=numpy.int64), faces
    return numpy.concatenate(points), numpy.concatenate(triangles), faces


def Pieces(count, first, second):
    """How many pieces the edges (first, second) join their points into: each point takes the lowest number among
    the points it is joined to, round after round, until none changes."""
    label = numpy.arange(count, dtype=numpy.int64)
    while True:
        before = label
        label = label.copy()
        lower = numpy.minimum(label[first], label[second])
        numpy.minimum.at(label, before[first], lower)
        numpy.minimum.at(label, before[second], lower)
        while True:
            jumped = label[label]
            if numpy.array_equal(jumped, label):
                break
            label = jumped
        if numpy.array_equal(label, before):
            break
    used = numpy.unique(numpy.concatenate([first, second]))
    return int(numpy.unique(label[used]).size)


def Measured(points, triangles):
    """A mesh as its triangles say it: how many, its box, and whether it is closed and one piece."""
    if not len(triangles):
        return {"triangles": 0}
    low, high = points.min(axis=0), points.max(axis=0)
    keys = numpy.round((points - low) / WELD).astype(numpy.int64)
    _, welded = numpy.unique(keys, axis=0, return_inverse=True)
    welded = welded.reshape(-1)
    count = int(welded.max()) + 1
    corners = welded[triangles]
    whole = (corners[:, 0] != corners[:, 1]) & (corners[:, 1] != corners[:, 2]) & (corners[:, 2] != corners[:, 0])
    corners = corners[whole]
    ends = numpy.concatenate([corners[:, [0, 1]], corners[:, [1, 2]], corners[:, [2, 0]]])
    ends.sort(axis=1)
    edges, uses = numpy.unique(ends[:, 0] * count + ends[:, 1], return_counts=True)
    open_edges = int((uses == 1).sum())
    shared_edges = int((uses > 2).sum())
    pieces = Pieces(count, edges // count, edges % count) if len(edges) else 0
    return {"triangles": int(len(triangles)), "points": count,
            "min": [round(float(value), 5) for value in low], "max": [round(float(value), 5) for value in high],
            "size": [round(float(value), 5) for value in high - low],
            "open_edges": open_edges, "shared_edges": shared_edges, "pieces": pieces,
            "closed": open_edges == 0 and shared_edges == 0}


def Evaluated(mesh):
    """A mesh's objects as their modifiers leave them: each its mesh and the matrix that places it."""
    graph = bpy.context.evaluated_depsgraph_get()
    graph.update()
    return [(thing.evaluated_get(graph).data, thing.matrix_world.copy()) for thing in mesh.collection.objects
            if thing.type == "MESH"]


def GeometryOf(mesh):
    """A mesh's points in the object's frame, its triangles, and its faces counted."""
    return Geometry(Evaluated(mesh))


def Points(mesh):
    return GeometryOf(mesh)[0]


def Box(mesh):
    """A mesh's box as {"min", "max"}; None of a mesh with no points."""
    points = Points(mesh)
    if not len(points):
        return None
    return {"min": [float(value) for value in points.min(axis=0)],
            "max": [float(value) for value in points.max(axis=0)]}


def Facts(mesh):
    """What is measured of a mesh as it is now (Measured), kept for the session."""
    if mesh.name not in STATE["facts"]:
        points, triangles, _ = GeometryOf(mesh)
        STATE["facts"][mesh.name] = Measured(points, triangles)
    return STATE["facts"][mesh.name]


# ---- the trees' helpers
def Tree(name, inputs=()):
    """A node group for a modifier: geometry out, and the inputs named (each its socket's kind), which the
    modifier then shows as numbers to change.  Answers the tree, its in and out nodes, and each input's identifier
    by its name."""
    tree = bpy.data.node_groups.new(name, "GeometryNodeTree")
    tree.is_modifier = True
    tree.interface.new_socket("Geometry", in_out="OUTPUT", socket_type="NodeSocketGeometry")
    identifiers = {}
    for label, kind in inputs:
        identifiers[label] = tree.interface.new_socket(label, in_out="INPUT", socket_type=kind).identifier
    return tree, tree.nodes.new("NodeGroupInput"), tree.nodes.new("NodeGroupOutput"), identifiers


def Node(tree, kind, **settings):
    node = tree.nodes.new(kind)
    for key, value in settings.items():
        setattr(node, key, value)
    return node


def Math(tree, operation, one, other=None):
    """A Math node over two values, each a socket or a number."""
    node = Node(tree, "ShaderNodeMath", operation=operation)
    for index, value in enumerate((one, other)):
        if value is None:
            continue
        if isinstance(value, (int, float)):
            node.inputs[index].default_value = value
        else:
            tree.links.new(value, node.inputs[index])
    return node.outputs[0]


def Taken(tree, meshes, space="RELATIVE"):
    """A mesh (or several, as one) brought into a tree: its collection's objects, each where it stands, as one
    geometry in the frame of the object the tree is on."""
    taken = []
    for mesh in (meshes if isinstance(meshes, (list, tuple)) else [meshes]):
        collection = Node(tree, "GeometryNodeCollectionInfo", transform_space=space)
        collection.inputs["Collection"].default_value = mesh.collection
        collection.label = mesh.name
        realized = Node(tree, "GeometryNodeRealizeInstances")
        tree.links.new(collection.outputs["Instances"], realized.inputs["Geometry"])
        taken.append(realized.outputs["Geometry"])
    if len(taken) == 1:
        return taken[0]
    joined = Node(tree, "GeometryNodeJoinGeometry")
    for geometry in reversed(taken):
        tree.links.new(geometry, joined.inputs["Geometry"])
    return joined.outputs["Geometry"]


def Scaled(tree, vector, amount):
    """A vector times a value, each a socket (the value a number too)."""
    node = Node(tree, "ShaderNodeVectorMath", operation="SCALE")
    tree.links.new(vector, node.inputs[0])
    if isinstance(amount, (int, float)):
        node.inputs["Scale"].default_value = amount
    else:
        tree.links.new(amount, node.inputs["Scale"])
    return node.outputs["Vector"]


def Faded(tree, distance, fade, near, far):
    """A share from a distance: `near` at none, `far` at the fade and beyond, with no step between."""
    share = Node(tree, "ShaderNodeMapRange", interpolation_type="SMOOTHSTEP")
    tree.links.new(distance, share.inputs["Value"])
    tree.links.new(fade, share.inputs["From Max"])
    share.inputs["From Min"].default_value = 0.0
    share.inputs["To Min"].default_value = near
    share.inputs["To Max"].default_value = far
    return share.outputs["Result"]


def Whole(tree, geometry):
    """A boolean's mesh made fit to show: its faces of more than four sides cut into triangles, and the edges its
    faces turn sharply at (a cut's crisp edge) shaded apart, where shading them as one skin draws teeth."""
    corners = Node(tree, "GeometryNodeInputMeshFaceNeighbors")
    many = Node(tree, "FunctionNodeCompare", data_type="INT", operation="GREATER_THAN")
    one, other = [socket for socket in many.inputs if socket.enabled and socket.type == "INT"][:2]
    tree.links.new(corners.outputs["Vertex Count"], one)
    other.default_value = 4
    cut = Node(tree, "GeometryNodeTriangulate")
    tree.links.new(geometry, cut.inputs["Mesh"])
    tree.links.new(many.outputs["Result"], cut.inputs["Selection"])
    turn = Node(tree, "GeometryNodeInputMeshEdgeAngle")
    crisp = Node(tree, "GeometryNodeSetShadeSmooth", domain="EDGE")
    tree.links.new(cut.outputs["Mesh"], crisp.inputs["Geometry"])
    tree.links.new(Math(tree, "GREATER_THAN", turn.outputs["Unsigned Angle"], CREASE), crisp.inputs["Selection"])
    crisp.inputs["Shade Smooth"].default_value = False
    return crisp.outputs["Geometry"]


def Give(modifier, identifier, value):
    """Set a nodes modifier's input: Blender 5.3 keeps them in its properties, earlier ones on the modifier."""
    try:
        modifier.properties.inputs[identifier]["value"] = value
    except AttributeError:
        modifier[identifier] = value


# ---- the whole
def Keyed(value, keys):
    for key in keys:
        value = value[int(key)] if isinstance(value, list) else value[key]
    return value


def FromFile(source):
    """A mesh a file holds, read once: a collection named for the node whose file it is."""
    path = source["file"]
    if path not in STATE["files"]:
        started = time.time()
        name = source.get("node") or os.path.splitext(os.path.basename(path))[0]
        mesh = Mesh(name)
        mesh.collection.objects.link(Imported(path, name))
        STATE["files"][path] = mesh
        points, triangles, _ = GeometryOf(mesh)
        facts = STATE["facts"][mesh.name] = Measured(points, triangles)
        print("read {0}: {1} triangles in {2:.1f} s".format(name, facts.get("triangles", 0), time.time() - started),
              flush=True)
        fault = placing.Unfit("{0}'s mesh".format(name), facts, STATE["size"])
        if fault:
            Refuse(fault)
    return STATE["files"][path]


def Source(source, kind):
    if "value" in source:
        return source["value"]
    if "file" in source:
        return FromFile(source) if kind == "mesh" else source["file"]
    return Keyed(STATE["made"][(source["node"], source["output"])], source["key"])


def Module(path):
    spec = importlib.util.spec_from_file_location("node_type_" + os.path.splitext(os.path.basename(path))[0], path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def Built(said, kit):
    """One node of the session built: its inputs gathered, its type's script run, and what it made kept."""
    started = time.time()
    inputs = {}
    for port, given in said["in"].items():
        spec = given["spec"]
        found = [Source(source, spec["kind"]) for source in given["from"]]
        inputs[port] = found if spec.get("many") or (spec["kind"] == "values" and len(found) > 1) else found[0]
        if spec.get("closed"):
            for mesh in found:
                fault = placing.NotClosed("{0}'s {1} ({2})".format(said["id"], port, mesh.name), Facts(mesh),
                                          "it is asked for as a solid")
                if fault:
                    Refuse(fault)
    call = Call(said, inputs, STATE["size"])
    if said["script"] is None:
        # A where the session reckons, since something it reads was found here.
        try:
            call.Value("out", placing.Where(inputs))
        except ValueError as error:
            Refuse("node '{0}': {1}".format(said["id"], error))
    else:
        Module(said["script"]).Build(call, kit)
    bpy.context.view_layer.update()
    for port, kind in said["out"].items():
        if kind == "mesh":
            if port not in call.meshes:
                raise SystemExit("node {0}'s script made no {1}".format(said["id"], port))
            STATE["made"][(said["id"], port)] = call.meshes[port]
        else:
            if port not in call.values:
                raise SystemExit("node {0}'s script answered no {1}".format(said["id"], port))
            STATE["made"][(said["id"], port)] = call.values[port]
    told = dict(call.told)
    first = next(iter(said["out"]))
    if said["out"][first] == "mesh":
        pieces = Evaluated(call.meshes[first])
        for mesh, _ in pieces:
            mesh.calc_loop_triangles()
        told["triangles"] = sum(len(mesh.loop_triangles) for mesh, _ in pieces)
    seconds = round(time.time() - started, 1)
    if said.get("picture") and said["out"][first] == "mesh":
        PictureOfNode(said["id"], call.meshes[first], said["picture"])
    print("built {0} ({1}) in {2:.1f} s{3}".format(
        said["id"], said["type"], seconds, "".join(", {0} {1}".format(key, value) for key, value in told.items())),
        flush=True)
    return {"seconds": seconds, "told": told, "values": call.values}


def Single(mesh):
    """A mesh's objects as one new mesh, in the object's frame."""
    tree, _, answer, _ = Tree("as one")
    tree.links.new(Taken(tree, mesh), answer.inputs["Geometry"])
    thing = bpy.data.objects.new("as one", bpy.data.meshes.new("as one"))
    bpy.context.scene.collection.objects.link(thing)
    thing.modifiers.new("as one", "NODES").node_group = tree
    graph = bpy.context.evaluated_depsgraph_get()
    graph.update()
    result = bpy.data.meshes.new_from_object(thing.evaluated_get(graph))
    old = thing.data
    bpy.data.objects.remove(thing)
    bpy.data.meshes.remove(old)
    bpy.data.node_groups.remove(tree)
    return result


# ---- a node's picture (the editor's graph shows it in the node's box)
def PictureScene():
    """The scene the pictures are rendered in, made once: a camera, and for each picture the objects it is of.
    It is apart from the session's own scene, so nothing there is shown, hidden or reckoned again for a
    picture's sake."""
    scene = bpy.data.scenes.get(PICTURES)
    if scene is not None:
        return scene
    scene = bpy.data.scenes.new(PICTURES)
    scene.render.engine = "BLENDER_WORKBENCH"
    shading = scene.display.shading
    shading.light = "MATCAP"
    try:
        shading.studio_light = PICTURE_CLAY
    except TypeError:
        shading.light = "STUDIO"
    shading.color_type = "SINGLE"
    shading.single_color = (0.8, 0.8, 0.8)
    shading.show_cavity = True
    shading.cavity_type = "BOTH"
    scene.render.resolution_x = scene.render.resolution_y = PICTURE_SIDE
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = True
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.view_settings.view_transform = "Standard"
    camera = bpy.data.objects.new(PICTURES, bpy.data.cameras.new(PICTURES))
    camera.data.type = "ORTHO"
    scene.collection.objects.link(camera)
    scene.camera = camera
    return scene


def Pictured(pieces, path):
    """A mesh's picture written at path: clay, seen from in front of it, to its right and above (the object's
    front is +Y, up +Z), framed to what is seen of it, the ground clear.  pieces: each a mesh and the matrix that
    places it.  Whether it was written: a mesh with no faces has none."""
    points = []
    for data, placed in pieces:
        if not len(data.vertices) or not len(data.polygons):
            continue
        own = numpy.empty(len(data.vertices) * 3, dtype=numpy.float32)
        data.vertices.foreach_get("co", own)
        matrix = numpy.array(placed, dtype=numpy.float64)
        points.append(own.reshape(-1, 3).astype(numpy.float64) @ matrix[:3, :3].T + matrix[:3, 3])
    if not points:
        return False
    points = numpy.concatenate(points)
    low, high = points.min(axis=0), points.max(axis=0)
    reach = max(float(numpy.linalg.norm(high - low)), 1.0e-6)
    # Framed to what the camera sees of it, not to its box's diagonal: a ball would fill half the picture.
    toward = numpy.array(PICTURE_FROM) / numpy.linalg.norm(PICTURE_FROM)
    right = numpy.cross(-toward, (0.0, 0.0, 1.0))
    right /= numpy.linalg.norm(right)
    up = numpy.cross(right, -toward)
    seen = points[::max(1, len(points) // 50000)] - 0.5 * (low + high)
    across, along = seen @ right, seen @ up
    middle = 0.5 * (low + high) + right * 0.5 * float(across.min() + across.max()) + \
        up * 0.5 * float(along.min() + along.max())
    wide = max(float(across.max() - across.min()), float(along.max() - along.min()), 1.0e-6)
    scene = PictureScene()
    camera = scene.camera
    camera.location = [float(value) for value in middle + toward * reach * 2.0]
    camera.rotation_euler = Vector([-float(value) for value in toward]).to_track_quat("-Z", "Y").to_euler()
    camera.data.ortho_scale = wide * 1.08
    camera.data.clip_start, camera.data.clip_end = reach * 0.01, reach * 4.0
    shown = []
    for data, placed in pieces:
        thing = bpy.data.objects.new(PICTURES + " mesh", data)
        thing.matrix_world = placed
        scene.collection.objects.link(thing)
        shown.append(thing)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    scene.render.filepath = path
    try:
        bpy.ops.render.render(write_still=True, scene=scene.name)
    finally:
        for thing in shown:
            bpy.data.objects.remove(thing)
    return os.path.isfile(path)


def PictureOfNode(name, mesh, path):
    """A node's picture, of its mesh as the session holds it: copies of what its objects are reckoned to already,
    so nothing is added to the session's own scene and nothing there is reckoned again (a mesh taken through a
    new modifier there cost as long as the node itself).  A picture that cannot be made is told and the session
    goes on: nothing is built from a picture."""
    started = time.time()
    copies = []
    try:
        graph = bpy.context.evaluated_depsgraph_get()
        for thing in mesh.collection.objects:
            if thing.type == "MESH":
                copies.append((bpy.data.meshes.new_from_object(thing.evaluated_get(graph)), thing.matrix_world.copy()))
        written = Pictured(copies, path)
    except Exception as failure:      # noqa: BLE001 (a picture never stops a build)
        print("no picture of {0}: {1}".format(name, failure), flush=True)
        return
    finally:
        for data, _ in copies:
            bpy.data.meshes.remove(data)
    if written:
        print("pictured {0} in {1:.1f} s".format(name, time.time() - started), flush=True)


def PictureOfFile(job):
    """A picture of a mesh a file holds that the session does not read (a file node's or a process's that no
    Blender node of this session takes): the file imported as it is, pictured and let go."""
    started = time.time()
    before = set(bpy.data.objects)
    made = []
    try:
        bpy.ops.import_scene.gltf(filepath=job["file"])
        made = [thing for thing in bpy.data.objects if thing not in before]
        bpy.context.view_layer.update()
        written = Pictured([(thing.data, thing.matrix_world.copy()) for thing in made if thing.type == "MESH"],
                           job["picture"])
    except Exception as failure:      # noqa: BLE001
        print("no picture of {0}: {1}".format(job["node"], failure), flush=True)
        return
    finally:
        old = [thing.data for thing in made if thing.type == "MESH"]
        for thing in made:
            bpy.data.objects.remove(thing)
        for data in old:
            if data.users == 0:
                bpy.data.meshes.remove(data)
    if written:
        print("pictured {0} in {1:.1f} s".format(job["node"], time.time() - started), flush=True)


def Written(data, path):
    """A mesh written as the game's glTF binary: up is +Y there."""
    scene = bpy.context.scene
    thing = bpy.data.objects.new("model", data)
    scene.collection.objects.link(thing)
    for other in scene.objects:
        other.select_set(other == thing)
    bpy.context.view_layer.objects.active = thing
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True,
                              export_apply=False)
    bpy.data.objects.remove(thing)


def Mended(mesh):
    """The slivers a boolean dropped, put back: each hole of at most SLIVER_HOLE sides in the skin filled.  The
    exact solver, cutting a skin an earlier cut left slivers in, now and then leaves one out (a triangle a
    fiftieth of a millimetre wide, on a scratch crate); the skin is then open by three edges.  Answers how many
    holes it filled: told in the stats, never done in silence."""
    made = bmesh.new()
    made.from_mesh(mesh)
    rims = [edge for edge in made.edges if len(edge.link_faces) == 1]
    filled = bmesh.ops.holes_fill(made, edges=rims, sides=SLIVER_HOLE)["faces"] if rims else []
    if filled:
        bmesh.ops.triangulate(made, faces=filled)
        made.to_mesh(mesh)
    made.free()
    return len(filled)


def Model(request, answer):
    """The model written and measured: its stats are a build's."""
    asked, size = request["model"], request["size"]
    mended = 0
    if "file" in asked:
        mesh = FromFile(asked)
        points, triangles, faces = GeometryOf(mesh)
    else:
        result = Single(STATE["made"][(asked["node"], asked["output"])])
        mended = Mended(result)
        if mended:
            print("mended {0} hole(s) of at most {1} sides the booleans left".format(mended, SLIVER_HOLE), flush=True)
        points, triangles, faces = Geometry([(result, Matrix.Identity(4))])
    whole = Measured(points, triangles)
    if not whole.get("triangles"):
        Refuse("the model holds no triangles")
    fault = placing.Outside(whole, size)
    if fault:
        Refuse("the model " + fault)
    if "file" not in asked:
        Written(result, asked["path"])
        bpy.data.meshes.remove(result)
    stats = {"tris": whole["triangles"], "quads": faces["quads"], "tri_faces": faces["tri_faces"],
             "ngons": faces["ngons"], "verts": whole["points"], "min": whole["min"], "max": whole["max"],
             "size": whole["size"], "box": size,
             "bbox_err_mm": round(max(abs(whole["size"][axis] - size[axis]) for axis in range(3)) * 1000, 1),
             "budget": int(request["budget"]), "closed": whole["closed"], "open_edges": whole["open_edges"],
             "shared_edges": whole["shared_edges"], "pieces": whole["pieces"],
             "nodes": {name: told["told"] for name, told in answer["nodes"].items()}, "mended": mended,
             "missing": []}
    with open(asked["stats"], "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(stats, indent=1) + "\n")
    print("the model: {0} triangles, {1}, box {2} m".format(
        stats["tris"], "one closed piece" if stats["closed"] and stats["pieces"] == 1 else
        "{0} piece(s), {1} open edge(s)".format(stats["pieces"], stats["open_edges"]),
        " x ".join("{0:.3f}".format(value) for value in stats["size"])), flush=True)
    return stats


def Saved(request):
    """The file to open and look at: every node's collection in it, the model's shown and the others a click away
    (hidden, they are still what the shown ones are made from)."""
    shown = request["model"].get("node") if request["model"] else None
    layers = bpy.context.view_layer.layer_collection.children
    for (name, port), made in STATE["made"].items():
        if isinstance(made, Mesh) and name != shown and made.collection.name in layers:
            layers[made.collection.name].hide_viewport = True
    for mesh in STATE["files"].values():
        if mesh.collection.name in layers:
            layers[mesh.collection.name].hide_viewport = True
    # The pictures' scene is the session's tool, not the model's: it is not kept in the file.
    scene = bpy.data.scenes.get(PICTURES)
    if scene is not None:
        for thing in list(scene.objects):
            bpy.data.objects.remove(thing)
        bpy.data.scenes.remove(scene)
    os.makedirs(os.path.dirname(request["blend"]), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=request["blend"], compress=True, check_existing=False)


def Main():
    with open(sys.argv[sys.argv.index("--") + 1], encoding="utf-8") as file:
        request = json.load(file)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    STATE["size"] = request["size"]
    kit = sys.modules[__name__]
    answer = {"nodes": {}}
    # The node being built when the graph is refused, which the editor's graph marks (combined-modelling.md G3):
    # the model's own node while the model is written, none while outputs are.
    building = None
    try:
        # The pictures of meshes that lie as files: one this session's nodes do not read is pictured now, while
        # the scene is empty; one they read, once it is read and they are built.
        taken = {source["file"] for said in request["nodes"] for given in said["in"].values()
                 for source in given["from"] if "file" in source}
        for job in request.get("pictures", []):
            if job["file"] not in taken:
                PictureOfFile(job)
        for said in request["nodes"]:
            building = said["id"]
            answer["nodes"][said["id"]] = Built(said, kit)
        building = None
        for job in request.get("pictures", []):
            if job["file"] in STATE["files"]:
                PictureOfNode(job["node"], STATE["files"][job["file"]], job["picture"])
        for entry in request["write"]:
            result = Single(STATE["made"][(entry["node"], entry["output"])])
            Written(result, entry["path"])
            bpy.data.meshes.remove(result)
        if request["model"]:
            building = request["model"].get("node") or request["model"].get("of")
            answer["stats"] = Model(request, answer)
    except Refused as refused:
        with open(request["problems"], "w", encoding="utf-8", newline="\n") as file:
            file.write(json.dumps([{"node": building, "said": str(refused)}], indent=1) + "\n")
        print("refused: {0}".format(refused), flush=True)
        return
    if request.get("blend"):
        Saved(request)
    with open(request["answer"], "w", encoding="utf-8", newline="\n") as file:
        file.write(json.dumps(answer, indent=1) + "\n")


if __name__ == "__main__":
    Main()
