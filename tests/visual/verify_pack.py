import argparse
import ast
import csv
import json
import math
import operator
from pathlib import Path


def expression(value, variables):
    if not isinstance(value, str):
        return value
    if "?" in value:
        condition, alternatives = value.split("?", 1)
        positive, negative = alternatives.split(":", 1)
        return expression(positive if expression(condition, variables) else negative, variables)
    operations = {ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul, ast.Div: operator.truediv,
                  ast.Eq: operator.eq, ast.Gt: operator.gt, ast.GtE: operator.ge}

    def visit(node):
        if isinstance(node, ast.Constant):
            return node.value
        if isinstance(node, ast.Name):
            return variables[node.id]
        if isinstance(node, ast.Attribute):
            return visit(node.value)[node.attr]
        if isinstance(node, ast.BinOp):
            return operations[type(node.op)](visit(node.left), visit(node.right))
        if isinstance(node, ast.Compare) and len(node.ops) == 1:
            return operations[type(node.ops[0])](visit(node.left), visit(node.comparators[0]))
        if isinstance(node, ast.Call):
            return visit(node.func)(*[visit(argument) for argument in node.args])
        raise ValueError(f"Unsupported Molang expression: {value}")

    return visit(ast.parse(value.strip(), mode="eval").body)


def main():
    parser = argparse.ArgumentParser(description="Verify actual PlayerESP pack geometry against recorded module packets.")
    parser.add_argument("samples", type=Path)
    parser.add_argument("pack", type=Path)
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    read = lambda relative: json.loads((args.pack / relative).read_text(encoding="utf-8"))
    entity = read("entity/solar_player_esp.entity.json")["minecraft:client_entity"]["description"]
    geometry = {model["description"]["identifier"]: model for model in
                read("models/entity/solar_player_esp.geo.json")["minecraft:geometry"]}
    controller = read("render_controllers/solar_player_esp.render_controllers.json")["render_controllers"][entity["render_controllers"][0]]
    animation = read("animations/solar_player_esp.animation.json")["animations"][entity["animations"]["bounds"]]
    assert "bounds" in entity["scripts"]["animate"], "Scaling animation is not active"
    results = []
    with args.samples.open(newline="", encoding="utf-8") as samples:
        for row in csv.DictReader(samples):
            values = {key: float(value) for key, value in row.items() if key != "case"}
            variables = {"query": {"mark_variant": values["mark"], "skin_id": values["skin"]},
                         "Geometry": entity["geometry"], "math": {"floor": math.floor, "mod": math.fmod}}
            model = geometry[expression(controller["geometry"], variables)]
            minimum = [math.inf] * 3
            maximum = [-math.inf] * 3
            for bone in model["bones"]:
                scales = [expression(axis, variables) * values["scale"] for axis in
                          animation["bones"][bone["name"]]["scale"]]
                for cube in bone["cubes"]:
                    for axis in range(3):
                        minimum[axis] = min(minimum[axis], cube["origin"][axis] * scales[axis] / 16)
                        maximum[axis] = max(maximum[axis], (cube["origin"][axis] + cube["size"][axis]) * scales[axis] / 16)
            expected_min = [-values["width"] / 2, values["height"] / 2 if values["half"] else 0, -values["depth"] / 2]
            expected_max = [values["width"] / 2, values["height"], values["depth"] / 2]
            error = max(abs(actual - expected) for actual, expected in zip(minimum + maximum, expected_min + expected_max))
            assert error < 0.001, f"{row['case']}: rendered geometry differs from the hitbox by {error} blocks"
            results.append({"case": row["case"], "minimum": minimum, "maximum": maximum, "maximumError": error})
    args.report.write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print(f"Actual pack geometry verified: {len(results)} cases; maximum error {max(r['maximumError'] for r in results):.6f} blocks")


if __name__ == "__main__":
    main()
