"""The type `boolean` (combined-modelling.md, "The booleans' edges"): b taken from, added to or kept within a,
its edge one of three ways (D3):

    tool     the exact boolean and nothing after but its many-sided faces cut to triangles and its crisp edges
             shaded apart: the edge is the tool's own shape
    band     the exact boolean, then the skin evened within band_mm of the seam, its share fading to nothing at the
             band's edge, each pass drawn in and pushed back out so the band does not sink
    volume   a and b as signed distance grids at voxel_mm, the boolean taken there with its edge rounded to
             radius_mm, and a mesh again: the whole skin is laid out anew
"""
import math

DRAWN_IN, PUSHED_OUT = 0.5, -0.53      # a pass of the band's evening: towards its neighbours' middle, and back


def CutTree(kit, name, operation, a, others, band):
    """The exact boolean; with band, the skin evened in a band round its seam."""
    tree, given, answer, identifiers = kit.Tree(name, [("Band", "NodeSocketFloat"), ("Passes", "NodeSocketInt")]
                                                if band else [])
    cut = kit.Node(tree, "GeometryNodeMeshBoolean", operation=operation.upper(), solver="EXACT")
    # A difference takes the second from the first; the others take every mesh as one list.
    tree.links.new(kit.Taken(tree, a), cut.inputs["Mesh 1" if operation == "difference" else "Mesh 2"])
    tree.links.new(kit.Taken(tree, others), cut.inputs["Mesh 2"])
    if not band:
        tree.links.new(kit.Whole(tree, cut.outputs["Mesh"]), answer.inputs["Geometry"])
        return tree, identifiers
    # How far each point lies from the seam, and from that its share of the evening: all at the seam, none at the
    # band's edge, with no step between.
    seam = kit.Node(tree, "GeometryNodeSeparateGeometry", domain="EDGE")
    tree.links.new(cut.outputs["Mesh"], seam.inputs["Geometry"])
    tree.links.new(cut.outputs["Intersecting Edges"], seam.inputs["Selection"])
    near = kit.Node(tree, "GeometryNodeProximity", target_element="EDGES")
    tree.links.new(seam.outputs["Selection"], near.inputs["Target"])
    # The seam's slivers (two skins cut through one another leave points a hair apart) are left as they are:
    # welding them by distance was tried and opened the skin (58 open edges on the head's mouth).
    kept = kit.Node(tree, "GeometryNodeCaptureAttribute", domain="POINT")
    kept.capture_items.new("FLOAT", "Share")
    tree.links.new(cut.outputs["Mesh"], kept.inputs["Geometry"])
    tree.links.new(kit.Faded(tree, near.outputs["Distance"], given.outputs["Band"], 1.0, 0.0), kept.inputs["Share"])
    # The passes: each point towards the middle of its neighbours, and back out by a little more.
    begin, end = kit.Node(tree, "GeometryNodeRepeatInput"), kit.Node(tree, "GeometryNodeRepeatOutput")
    begin.pair_with_output(end)
    tree.links.new(given.outputs["Passes"], begin.inputs["Iterations"])
    tree.links.new(kept.outputs["Geometry"], begin.inputs["Geometry"])
    where = kit.Node(tree, "GeometryNodeInputPosition")
    middle = kit.Node(tree, "GeometryNodeBlurAttribute", data_type="FLOAT_VECTOR")
    tree.links.new(where.outputs["Position"], middle.inputs["Value"])
    middle.inputs["Iterations"].default_value = 1
    towards = kit.Node(tree, "ShaderNodeVectorMath", operation="SUBTRACT")
    tree.links.new(middle.outputs["Value"], towards.inputs[0])
    tree.links.new(where.outputs["Position"], towards.inputs[1])
    flowing = begin.outputs["Geometry"]
    for amount in (DRAWN_IN, PUSHED_OUT):
        put = kit.Node(tree, "GeometryNodeSetPosition")
        tree.links.new(flowing, put.inputs["Geometry"])
        tree.links.new(kit.Scaled(tree, towards.outputs["Vector"], kit.Math(tree, "MULTIPLY", kept.outputs["Share"],
                                                                         amount)), put.inputs["Offset"])
        flowing = put.outputs["Geometry"]
    tree.links.new(flowing, end.inputs["Geometry"])
    tree.links.new(kit.Whole(tree, end.outputs["Geometry"]), answer.inputs["Geometry"])
    return tree, identifiers


def VolumeTree(kit, name, operation, a, others):
    """The boolean taken between signed distance grids, its edge rounded to a radius.  Each grid holds, near its
    skin, how far a place lies outside it (inside is less than nothing).  With a the first's and b the second's,
    and r the radius, the rounded operations are (hg_sdf's, exact where the two skins meet squarely):

        union        max(r, min(a, b)) - length(max(r - a, 0), max(r - b, 0))
        intersect    min(-r, max(a, b)) + length(max(r + a, 0), max(r + b, 0))
        difference   the intersection of a and -b

    reckoned at the voxels of the plain boolean's own grid, from which the mesh is then drawn.

    Blender's Field to Grid answers a grid of plain numbers, not one of distances: Grid to Mesh then draws what is
    over nothing as the solid, so the skin comes out facing inwards, and with it a second skin where the grid's
    numbers end inside the model.  The second is taken out by where it lies (further inside the plain boolean
    than the rounding ever reaches) and the first is turned to face outwards."""
    tree, given, answer, identifiers = kit.Tree(name, [("Voxel", "NodeSocketFloat"), ("Radius", "NodeSocketFloat"),
                                                       ("Reach", "NodeSocketInt")])
    grids = []
    for geometry in (kit.Taken(tree, a), kit.Taken(tree, others)):
        grid = kit.Node(tree, "GeometryNodeMeshToSDFGrid")
        tree.links.new(geometry, grid.inputs["Mesh"])
        tree.links.new(given.outputs["Voxel"], grid.inputs["Voxel Size"])
        tree.links.new(given.outputs["Reach"], grid.inputs["Band Width"])
        grids.append(grid.outputs["SDF Grid"])
    plain = kit.Node(tree, "GeometryNodeSDFGridBoolean", operation=operation.upper())
    tree.links.new(grids[0], plain.inputs["Grid 1" if operation == "difference" else "Grid 2"])
    tree.links.new(grids[1], plain.inputs["Grid 2"])
    where = kit.Node(tree, "GeometryNodeInputPosition")
    values = []
    for grid in grids:
        sample = kit.Node(tree, "GeometryNodeSampleGrid", data_type="FLOAT")
        tree.links.new(grid, sample.inputs["Grid"])
        tree.links.new(where.outputs["Position"], sample.inputs["Position"])
        values.append(sample.outputs["Value"])
    radius = given.outputs["Radius"]
    one, other = values[0], values[1]
    if operation == "difference":
        other = kit.Math(tree, "MULTIPLY", other, -1.0)
    if operation == "union":
        flat = kit.Math(tree, "MAXIMUM", radius, kit.Math(tree, "MINIMUM", one, other))
        sides = [kit.Math(tree, "MAXIMUM", kit.Math(tree, "SUBTRACT", radius, value), 0.0) for value in (one, other)]
    else:
        flat = kit.Math(tree, "MINIMUM", kit.Math(tree, "MULTIPLY", radius, -1.0),
                        kit.Math(tree, "MAXIMUM", one, other))
        sides = [kit.Math(tree, "MAXIMUM", kit.Math(tree, "ADD", radius, value), 0.0) for value in (one, other)]
    across = kit.Math(tree, "SQRT", kit.Math(tree, "ADD", kit.Math(tree, "MULTIPLY", sides[0], sides[0]),
                                             kit.Math(tree, "MULTIPLY", sides[1], sides[1])))
    rounded = kit.Math(tree, "SUBTRACT" if operation == "union" else "ADD", flat, across)
    field = kit.Node(tree, "GeometryNodeFieldToGrid", data_type="FLOAT")
    field.grid_items.new("FLOAT", "Value")
    tree.links.new(plain.outputs["Grid"], field.inputs["Topology"])
    tree.links.new(rounded, field.inputs["Value"])
    mesh = kit.Node(tree, "GeometryNodeGridToMesh")
    tree.links.new(field.outputs["Value"], mesh.inputs["Grid"])
    mesh.inputs["Threshold"].default_value = 0.0
    mesh.inputs["Adaptivity"].default_value = 0.0
    deep = kit.Node(tree, "GeometryNodeSampleGrid", data_type="FLOAT")
    tree.links.new(plain.outputs["Grid"], deep.inputs["Grid"])
    tree.links.new(where.outputs["Position"], deep.inputs["Position"])
    within = kit.Math(tree, "LESS_THAN", deep.outputs["Value"],
                      kit.Math(tree, "MULTIPLY", kit.Math(tree, "ADD", radius, given.outputs["Voxel"]), -1.0))
    skin = kit.Node(tree, "GeometryNodeDeleteGeometry", domain="POINT")
    tree.links.new(mesh.outputs["Mesh"], skin.inputs["Geometry"])
    tree.links.new(within, skin.inputs["Selection"])
    turned = kit.Node(tree, "GeometryNodeFlipFaces")
    tree.links.new(skin.outputs["Geometry"], turned.inputs["Mesh"])
    smooth = kit.Node(tree, "GeometryNodeSetShadeSmooth")
    tree.links.new(turned.outputs["Mesh"], smooth.inputs[0])
    tree.links.new(smooth.outputs[0], answer.inputs["Geometry"])
    return tree, identifiers


def Build(node, kit):
    a, others = node.inputs["a"], node.inputs["b"]
    operation, edge = node.inputs["operation"], node.inputs["edge"]
    # Two meshes that do not meet were made in two frames, or one stands in the wrong place (D7).
    box = kit.Box(a)
    if box is None:
        kit.Refuse("{0}'s a ({1}) holds no points".format(node.id, a.name))
    for other in others:
        apart = kit.placing.Apart(box, kit.Facts(other))
        if apart > 0.0:
            kit.Refuse("{0}'s b ({1}) stands {2:.1f} mm from its a ({3}): the two do not meet, so nothing would "
                       "be {4}".format(node.id, other.name, apart * 1000.0, a.name,
                                       {"difference": "cut", "union": "joined", "intersect": "left"}[operation]))
    if edge == "volume":
        tree, identifiers = VolumeTree(kit, "{0}: {1} in volume".format(node.id, operation), operation, a, others)
        _, modifier = node.Object(tree)
        kit.Give(modifier, identifiers["Voxel"], node.inputs["voxel_mm"] / 1000.0)
        kit.Give(modifier, identifiers["Radius"], node.inputs["radius_mm"] / 1000.0)
        # The grids must know the distance as far in as the rounding reaches.
        kit.Give(modifier, identifiers["Reach"], int(math.ceil(node.inputs["radius_mm"] / node.inputs["voxel_mm"])) + 3)
        return
    band = edge == "band"
    tree, identifiers = CutTree(kit, "{0}: {1}{2}".format(node.id, operation, ", a band evened" if band else ""),
                                operation, a, others, band)
    _, modifier = node.Object(tree)
    if band:
        kit.Give(modifier, identifiers["Band"], node.inputs["band_mm"] / 1000.0)
        kit.Give(modifier, identifiers["Passes"], int(node.inputs["passes"]))
