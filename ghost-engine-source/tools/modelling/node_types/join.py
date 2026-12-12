"""The type `join`: meshes kept together as one mesh, each a piece of its own, nothing cut and nothing welded."""


def Build(node, kit):
    meshes = node.inputs["meshes"]
    tree, _, answer, _ = kit.Tree("{0}: {1} together".format(node.id, ", ".join(mesh.name for mesh in meshes)))
    tree.links.new(kit.Taken(tree, meshes), answer.inputs["Geometry"])
    node.Object(tree)
