"""The type `lay` (combined-modelling.md, "The booleans' edges and the lay"; Sands' head took Meshy's mouth so,
its steps 19 to 22): a skin set on another mesh's surface.

Each point of the skin sends a ray from reach_mm outside it, back along its own normal, for twice the reach: where
the ray meets `onto`, the point goes there.  How much of the way it goes fades to nothing within fade_mm of
onto's open rim (a patch has one) and outside `within`, the closed mesh the lay is kept inside, so the skin
never steps.  With passes and voxel_mm it is done that many times and the whole skin laid out anew at voxel_mm
after each: a point whose ray fell into a slot drops alone, and only new points on the slot's walls find their
own places the next time.
"""
import numpy

NORMAL_EVENED = 2                      # passes: the rays leave along the skin's normals, evened this often
GUIDE_VOXELS, GUIDE_BAND = 4.0, 6      # within's distance grid: voxels to a fade, and how many voxels deep it knows


def LayTree(kit, name, skin, onto, within, rimmed, laid_out):
    inputs = [("Reach", "NodeSocketFloat"), ("Fade", "NodeSocketFloat")]
    if laid_out:
        inputs += [("Passes", "NodeSocketInt"), ("Voxel", "NodeSocketFloat")]
    tree, given, answer, identifiers = kit.Tree(name, inputs)
    parts = kit.Taken(tree, onto)
    rim = None
    if rimmed:
        faces = kit.Node(tree, "GeometryNodeInputMeshEdgeNeighbors")
        rim = kit.Node(tree, "GeometryNodeSeparateGeometry", domain="EDGE")
        tree.links.new(parts, rim.inputs["Geometry"])
        tree.links.new(kit.Math(tree, "LESS_THAN", faces.outputs["Face Count"], 1.5), rim.inputs["Selection"])
    solid = None
    if within is not None:
        solid = kit.Node(tree, "GeometryNodeMeshToSDFGrid")
        tree.links.new(kit.Taken(tree, within), solid.inputs["Mesh"])
        tree.links.new(kit.Math(tree, "DIVIDE", given.outputs["Fade"], GUIDE_VOXELS), solid.inputs["Voxel Size"])
        solid.inputs["Band Width"].default_value = GUIDE_BAND
    flowing = kit.Taken(tree, skin)
    if laid_out:
        begin, end = kit.Node(tree, "GeometryNodeRepeatInput"), kit.Node(tree, "GeometryNodeRepeatOutput")
        begin.pair_with_output(end)
        tree.links.new(given.outputs["Passes"], begin.inputs["Iterations"])
        tree.links.new(flowing, begin.inputs["Geometry"])
        flowing = begin.outputs["Geometry"]

    where = kit.Node(tree, "GeometryNodeInputPosition")
    evened = kit.Node(tree, "GeometryNodeBlurAttribute", data_type="FLOAT_VECTOR")
    tree.links.new(kit.Node(tree, "GeometryNodeInputNormal").outputs["Normal"], evened.inputs["Value"])
    evened.inputs["Iterations"].default_value = NORMAL_EVENED
    normal = kit.Node(tree, "ShaderNodeVectorMath", operation="NORMALIZE")
    tree.links.new(evened.outputs["Value"], normal.inputs[0])
    start = kit.Node(tree, "ShaderNodeVectorMath", operation="ADD")
    tree.links.new(where.outputs["Position"], start.inputs[0])
    tree.links.new(kit.Scaled(tree, normal.outputs["Vector"], given.outputs["Reach"]), start.inputs[1])
    ray = kit.Node(tree, "GeometryNodeRaycast")
    tree.links.new(parts, ray.inputs["Target Geometry"])
    tree.links.new(start.outputs["Vector"], ray.inputs["Source Position"])
    tree.links.new(kit.Scaled(tree, normal.outputs["Vector"], -1.0), ray.inputs["Ray Direction"])
    tree.links.new(kit.Math(tree, "MULTIPLY", given.outputs["Reach"], 2.0), ray.inputs["Ray Length"])
    move = kit.Math(tree, "MULTIPLY", kit.Math(tree, "SUBTRACT", given.outputs["Reach"], ray.outputs["Hit Distance"]),
                    ray.outputs["Is Hit"])
    if rim:
        near = kit.Node(tree, "GeometryNodeProximity", target_element="EDGES")
        tree.links.new(rim.outputs["Selection"], near.inputs["Geometry"])
        tree.links.new(ray.outputs["Hit Position"], near.inputs["Sample Position"])
        move = kit.Math(tree, "MULTIPLY", move, kit.Faded(tree, near.outputs["Distance"], given.outputs["Fade"],
                                                         0.0, 1.0))
    if solid:
        outside = kit.Node(tree, "GeometryNodeSampleGrid", data_type="FLOAT")
        tree.links.new(solid.outputs["SDF Grid"], outside.inputs["Grid"])
        tree.links.new(where.outputs["Position"], outside.inputs["Position"])
        move = kit.Math(tree, "MULTIPLY", move, kit.Faded(tree, outside.outputs["Value"], given.outputs["Fade"],
                                                         1.0, 0.0))
    put = kit.Node(tree, "GeometryNodeSetPosition")
    tree.links.new(flowing, put.inputs["Geometry"])
    tree.links.new(kit.Scaled(tree, normal.outputs["Vector"], move), put.inputs["Offset"])
    flowing = put.outputs["Geometry"]
    if laid_out:
        grid = kit.Node(tree, "GeometryNodeMeshToSDFGrid")
        tree.links.new(flowing, grid.inputs["Mesh"])
        tree.links.new(given.outputs["Voxel"], grid.inputs["Voxel Size"])
        grid.inputs["Band Width"].default_value = 3
        mesh = kit.Node(tree, "GeometryNodeGridToMesh")
        tree.links.new(grid.outputs["SDF Grid"], mesh.inputs["Grid"])
        mesh.inputs["Threshold"].default_value = 0.0
        mesh.inputs["Adaptivity"].default_value = 0.0
        tree.links.new(mesh.outputs["Mesh"], end.inputs["Geometry"])
        smooth = kit.Node(tree, "GeometryNodeSetShadeSmooth")
        tree.links.new(end.outputs["Geometry"], smooth.inputs[0])
        flowing = smooth.outputs[0]
    tree.links.new(flowing, answer.inputs["Geometry"])
    return tree, identifiers


def Build(node, kit):
    skin, onto, within = node.inputs["skin"], node.inputs["onto"], node.Input("within")
    laid_out = "passes" in node.inputs
    tree, identifiers = LayTree(kit, "{0}: the skin laid on {1}".format(node.id, onto.name), skin, onto, within,
                                kit.Facts(onto).get("open_edges", 0) > 0, laid_out)
    _, modifier = node.Object(tree)
    kit.Give(modifier, identifiers["Reach"], node.inputs["reach_mm"] / 1000.0)
    kit.Give(modifier, identifiers["Fade"], node.inputs["fade_mm"] / 1000.0)
    if laid_out:
        kit.Give(modifier, identifiers["Passes"], int(node.inputs["passes"]))
        kit.Give(modifier, identifiers["Voxel"], node.inputs["voxel_mm"] / 1000.0)
        return
    # Laid once, the skin keeps its points: how many of them went anywhere, and the furthest.
    before, after = kit.Points(skin), kit.Points(node.Mesh())
    if len(before) == len(after):
        moved = numpy.linalg.norm(after - before, axis=1)
        node.Tell(moved=int((moved > 1.0e-7).sum()), of=len(after), most_mm=round(float(moved.max()) * 1000.0, 2))
