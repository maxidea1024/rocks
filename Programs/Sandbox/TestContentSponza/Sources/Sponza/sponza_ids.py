"""Ids of the courtyard's assets and material parameters: always the same id for the same name."""
import uuid

NAMESPACE = uuid.UUID("7a8d1c52-3f0e-4c36-9b75-d1e24c90a611")


def make_id(*parts):
    return str(uuid.uuid5(NAMESPACE, ":".join(map(str, parts))))


def asset_id(name):
    return make_id("asset", name)
