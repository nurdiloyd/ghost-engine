"""The type `remesh`: a closed mesh's whole skin laid out anew, as the skin of its signed distance grid at voxel_mm.
Even faces everywhere, and nothing finer than the voxel kept."""


def Build(node, kit):
    mesh = node.inputs["mesh"]
    tree, given, answer, identifiers = kit.Tree("{0}: {1} laid out anew".format(node.id, mesh.name),
                                                [("Voxel", "NodeSocketFloat")])
    grid = kit.Node(tree, "GeometryNodeMeshToSDFGrid")
    tree.links.new(kit.Taken(tree, mesh), grid.inputs["Mesh"])
    tree.links.new(given.outputs["Voxel"], grid.inputs["Voxel Size"])
    grid.inputs["Band Width"].default_value = 3
    made = kit.Node(tree, "GeometryNodeGridToMesh")
    tree.links.new(grid.outputs["SDF Grid"], made.inputs["Grid"])
    made.inputs["Threshold"].default_value = 0.0
    made.inputs["Adaptivity"].default_value = 0.0
    smooth = kit.Node(tree, "GeometryNodeSetShadeSmooth")
    tree.links.new(made.outputs["Mesh"], smooth.inputs[0])
    tree.links.new(smooth.outputs[0], answer.inputs["Geometry"])
    _, modifier = node.Object(tree)
    kit.Give(modifier, identifiers["Voxel"], node.inputs["voxel_mm"] / 1000.0)
