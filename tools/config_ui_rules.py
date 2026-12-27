"""Compile offline field predicates. All field references are local to one INI."""
import math
import re
from graphlib import TopologicalSorter

CONTEXT = {
    "@running": (),
    "@automatic": ("AutoAWD",),
    "@nonBaseline": ("SuspDynamic",),
    "@terrain": (),
    "@substepCap": ("PhysicsHz", "MaxSubstepsPerFrame"),
    "@keepDiag": ("CoopDiagKeepOnToggle",),
    "@risingSpring": ("SuspSpringRise", "SuspSpringInitial"),
    "@suspensionPath": (),
}


def compile_rules(files, rows):
    # Bare keys are switches. Comparisons read raw resolved values, never
    # another predicate (a shared hook may inspect its own children's values).
    graphs = {name: TopologicalSorter() for name in files}
    for row in rows:
        if row.startswith("["):
            section = row[1:-1]
            fields = files[section]["Fields"]
            graph = graphs[section]
            continue
        key, unit, reload, expr, note = row.split(" | ")
        field = fields[key]
        if ("When" in field or not unit or not note or
                reload not in ("启停", "登记", "重挂", "重启", "热读", "派生") or
                field["Restart"] != (reload == "重启")):
            raise ValueError(f"{section}/{key} invalid rule or restart policy")
        clauses = []
        for clause in ([] if expr == "-" else expr.split()):
            terms = []
            for token in clause.split("/"):
                if token in CONTEXT:
                    if any(k not in fields for k in CONTEXT[token]):
                        raise ValueError(row)
                    terms.append(dict(Key=token, Op="context", Value=0))
                    continue
                m = re.fullmatch(r"([A-Za-z0-9_]+)(?:(=|!=|>)([0-9]+(?:[.][0-9]+)?))?", token)
                if not m or m[1] not in fields:
                    raise ValueError(f"unknown condition {section}/{key}: {token}")
                ref, op, value = m.groups()
                if not op:
                    if fields[ref]["Kind"] != "bool":
                        raise ValueError(row)
                    graph.add(key, ref)
                terms.append(dict(Key=ref, Op=op or "=", Value=float(value or 1)))
            clauses.append(terms)
        field.update(Unit=unit, Reload=reload, When=clauses, Effect=note,
                     SaveWarning=note if key in ("SoilRutLimit", "IceTerrainRestore") else "")
    for section, file in files.items():
        graph = graphs[section]
        fields = file["Fields"]
        for k, f in fields.items():
            if "When" not in f:
                raise ValueError(f"missing rule {section}/{k}")
            if f.get("Follow"):
                graph.add(k, f["Follow"])
        for rule in file["Constraints"] + file["RuntimeConstraints"]:
            graph.add(rule["target"], rule["source"])
        graph.prepare()


def canonical(f, v):
    if not math.isfinite(v):
        return False
    if f["Kind"].endswith("_zero_or") and v == 0:
        return True
    if not f["Min"] <= v <= f["Max"]:
        return False
    if f["Kind"] == "float" or f["Kind"] == "float_zero_or":
        return True
    if int(v) != v or (f["Kind"] == "int_lt" and v >= f["Max"]):
        return False
    return (not f["Allowed"] or v in f["Allowed"]) and (v == 0 or v >= f["RateFloor"])
