"""The type `place` (combined-modelling.md, "One frame", D7): a mesh made about an origin of its own, stood in the
object's frame at a place, once or several times.

Each place is an object that holds the mesh as it was made and carries the place as its own matrix; a mirrored
place is the same mesh seen across the object's middle.  Moved in the file, everything downstream follows, and
`pipeline.py recipe <name> adopt` reads where each stands back into the recipe (its "recipe_node", "recipe_place"
and "recipe_mirror").
"""
from mathutils import Matrix


def Build(node, kit):
    mesh = node.inputs["mesh"]
    tree, _, answer, _ = kit.Tree("{0}: {1} as it was made".format(node.id, mesh.name))
    tree.links.new(kit.Taken(tree, mesh, space="ORIGINAL"), answer.inputs["Geometry"])
    for place in kit.placing.Places(node.inputs["where"]):
        name = node.id + ("" if place["index"] == 0 else ".{0}".format(place["index"] + 1)) + \
            (".mirror" if place["mirror"] else "")
        thing, _ = node.Object(tree, name=name)
        thing.matrix_world = Matrix(place["matrix"])
        thing["recipe_node"], thing["recipe_place"], thing["recipe_mirror"] = \
            node.id, place["index"], bool(place["mirror"])
        thing["recipe_matrix"] = [float(value) for row in place["matrix"] for value in row]
