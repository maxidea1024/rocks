"""머티리얼 소스(.rmaterial)를 코드로 짓는 도구다.

콘텐츠 생성기(쇼케이스 make_showcase.py, 산맥 make_terrain.py, 지형 편집 표시
make_terrain_editor.py)가 함께 쓴다. 같은 입력은 byte까지 같은 글을 만든다.

사용 예:
    sys.path.insert(0, os.path.join(REPO, "Tools", "Material"))
    from material_graph import MaterialGraph, write_text

    g = MaterialGraph("M_Red", lambda *parts: str(uuid.uuid5(NAMESPACE, ":".join(map(str, parts)))))
    g.surface("Unlit", EmissiveColor=(1.0, 0.0, 0.0))
    write_text("M_Red.rmaterial", g.document("Red.", {}))
"""
import json


def write_text(path, text):
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


class Pin:
    def __init__(self, node, name):
        self.node = node
        self.name = name


class Node:
    def __init__(self, graph, node_id):
        self.graph = graph
        self.id = node_id

    def __getitem__(self, pin):
        return Pin(self, pin)


class MaterialGraph:
    """rocks.material-source 문서 하나를 짓는다. 숫자·튜플 인자는 상수 노드가 된다.

    make_id(*parts)는 이름 조각에서 GUID 글을 만든다. 생성기마다 자기 uuid5 이름 공간을 쓴다."""

    def __init__(self, name, make_id):
        self.name = name
        self.make_id = make_id
        self.nodes = []
        self.edges = []
        self.graph_id = make_id(name, "graph")
        self.output = self.add("Material.Output")

    def add(self, node_type, props_type=None, value=None):
        node_id = self.make_id(self.name, "node", len(self.nodes))
        node = {"id": node_id, "type": node_type, "typeVersion": 1}
        if props_type is not None:
            node["properties"] = {"type": props_type, "value": value}
        self.nodes.append(node)
        return Node(self, node_id)

    def pin(self, value):
        if isinstance(value, Pin):
            return value
        if isinstance(value, Node):
            return value["Result"]
        if isinstance(value, (int, float)):
            return self.add("Material.Constant", "ConstantProperties", {"r": float(value)})["Result"]
        if isinstance(value, tuple) and len(value) == 2:
            return self.add("Material.Constant2", "Constant2Properties",
                            {"r": float(value[0]), "g": float(value[1])})["Result"]
        if isinstance(value, tuple) and len(value) == 3:
            return self.add("Material.Constant3", "Constant3Properties",
                            {"constant": {"r": float(value[0]), "g": float(value[1]),
                                          "b": float(value[2]), "a": 1.0}})["Result"]
        raise TypeError(f"{self.name}: unsupported graph value {value!r}")

    def link(self, value, node, pin):
        source = self.pin(value)
        self.edges.append({"from": [source.node.id, source.name], "to": [node.id, pin]})

    def op(self, node_type, props_type=None, value=None, **inputs):
        node = self.add(node_type, props_type, value)
        for pin, source in inputs.items():
            if source is not None:
                self.link(source, node, pin)
        return node["Result"]

    # 수학
    def mul(self, a, b):
        return self.op("Material.Multiply", A=a, B=b)

    def add_(self, a, b):
        return self.op("Material.Add", A=a, B=b)

    def sub(self, a, b):
        return self.op("Material.Subtract", A=a, B=b)

    def div(self, a, b):
        return self.op("Material.Divide", A=a, B=b)

    def lerp(self, a, b, alpha):
        return self.op("Material.LinearInterpolate", A=a, B=b, Alpha=alpha)

    def sin(self, x, period=1.0):
        return self.op("Material.Sine", "SineProperties", {"period": period}, Input=x)

    def frac(self, x):
        return self.op("Material.Frac", Input=x)

    def abs_(self, x):
        return self.op("Material.Abs", Input=x)

    def saturate(self, x):
        return self.op("Material.Saturate", Input=x)

    def one_minus(self, x):
        return self.op("Material.OneMinus", Input=x)

    def power(self, base, exponent):
        return self.op("Material.Power", Base=base, Exponent=exponent)

    def min_(self, a, b):
        return self.op("Material.Min", A=a, B=b)

    def smoothstep(self, lo, hi, value):
        return self.op("Material.SmoothStep", Min=lo, Max=hi, Value=value)

    def mask(self, x, channels):
        value = {c: (c in channels) for c in "rgba"}
        return self.op("Material.ComponentMask", "ComponentMaskProperties", value, Input=x)

    def append(self, a, b):
        return self.op("Material.Append", A=a, B=b)

    def length(self, x):
        return self.op("Material.Length", Input=x)

    def distance(self, a, b):
        return self.op("Material.Distance", A=a, B=b)

    def cos(self, x, period=1.0):
        return self.op("Material.Cosine", "CosineProperties", {"period": period}, Input=x)

    def floor(self, x):
        return self.op("Material.Floor", Input=x)

    def max_(self, a, b):
        return self.op("Material.Max", A=a, B=b)

    def ddx(self, x):
        return self.op("Material.Ddx", Value=x)

    def ddy(self, x):
        return self.op("Material.Ddy", Value=x)

    def dot(self, a, b):
        return self.op("Material.DotProduct", A=a, B=b)

    def step(self, y, x):
        """HLSL step(y, x)다: x >= y면 1, 아니면 0."""
        return self.op("Material.Step", Y=y, X=x)

    def fmod(self, a, b):
        return self.op("Material.Fmod", A=a, B=b)

    def atan2(self, y, x):
        return self.op("Material.Arctangent2", Y=y, X=x)

    def normalize(self, x):
        return self.op("Material.Normalize", VectorInput=x)

    def desaturation(self, x, fraction):
        return self.op("Material.Desaturation", "DesaturationProperties", {}, Input=x,
                       Fraction=fraction)

    def black_body(self, temperature):
        return self.op("Material.BlackBody", Temp=temperature)

    def sphere_mask(self, a, b, radius, hardness):
        return self.op("Material.SphereMask", A=a, B=b, Radius=radius, Hardness=hardness)

    def depth_fade(self, opacity, distance):
        return self.op("Material.DepthFade", InOpacity=opacity, FadeDistance=distance)

    def scene_color(self, offset_fraction):
        node = self.add("Material.SceneColor", "SceneColorProperties",
                        {"inputMode": "OffsetFraction"})
        self.link(offset_fraction, node, "Input")
        return node["RGB"]

    def rotate_about_axis(self, axis, angle, pivot, position):
        return self.op("Material.RotateAboutAxis", "RotateAboutAxisProperties", {"period": 1.0},
                       NormalizedRotationAxis=axis, RotationAngle=angle, PivotPoint=pivot,
                       Position=position)

    def rotator(self, coordinate, speed):
        return self.op("Material.Rotator", "RotatorProperties", {"speed": speed},
                       Coordinate=coordinate)

    def bump_offset(self, coordinate, height, ratio):
        return self.op("Material.BumpOffset", "BumpOffsetProperties", {"referencePlane": 0.5},
                       Coordinate=coordinate, Height=height, HeightRatioInput=ratio)

    def vector_noise(self, position, function, quality=1):
        return self.op("Material.VectorNoise", "VectorNoiseProperties",
                       {"noiseFunction": function, "quality": quality}, Position=position)

    def custom(self, description, code, output_type, **inputs):
        """Custom Hlsl 노드다. 입력 이름이 핀 키이자 HLSL 인자 이름이다."""
        value = {"code": code, "outputType": output_type, "description": description,
                 "inputs": [{"inputName": name} for name in inputs]}
        return self.op("Material.CustomHlsl", "CustomHlslProperties", value, **inputs)

    # 입력
    def time(self):
        return self.op("Material.Time", "TimeProperties", {})

    def uv(self, u_tiling=1.0, v_tiling=1.0):
        return self.op("Material.TextureCoordinate", "TextureCoordinateProperties",
                       {"uTiling": u_tiling, "vTiling": v_tiling})

    def local_position(self):
        return self.add("Material.LocalPosition", "LocalPositionProperties", {})["XYZ"]

    def world_position(self):
        return self.add("Material.WorldPosition", "WorldPositionProperties", {})["XYZ"]

    def vertex_normal(self):
        return self.op("Material.VertexNormal")

    def object_position(self):
        return self.op("Material.ObjectPosition", "ObjectPositionProperties", {})

    def camera_vector(self):
        return self.op("Material.CameraVector")

    def transform_vector(self, value, source, destination):
        """UE Transform 노드(TransformVector)다. source·destination은 VectorTransformSource·
        VectorTransformDestination 이름(Tangent·Local·World·View·Camera)이다."""
        return self.op("Material.TransformVector", "TransformVectorProperties",
                       {"transformSourceType": source, "transformType": destination}, Input=value)

    def tangent_output(self, value):
        node = self.add("Material.TangentOutput")
        self.link(value, node, "Input")

    def reflection_vector(self):
        return self.op("Material.ReflectionVector", "ReflectionVectorProperties", {})

    def two_sided_sign(self):
        return self.op("Material.TwoSidedSign")

    def fresnel(self, exponent, base_reflect):
        return self.op("Material.Fresnel", ExponentIn=exponent, BaseReflectFractionIn=base_reflect)

    def panner(self, coordinate, speed):
        return self.op("Material.Panner", "PannerProperties", {}, Coordinate=coordinate,
                       Speed=speed)

    def noise(self, position, function, scale, levels=1, turbulence=False, out_min=0.0,
              out_max=1.0, quality=1):
        value = {"scale": scale, "quality": quality, "noiseFunction": function,
                 "turbulence": turbulence, "levels": levels, "outputMin": out_min,
                 "outputMax": out_max}
        return self.op("Material.Noise", "NoiseProperties", value, Position=position)

    def texture(self, texture_name, coordinates, sampler_type="Color", texture_class="Texture2D"):
        value = {"texture": {"assetId": self.make_id("asset", texture_name), "expectedClass": texture_class},
                 "samplerType": sampler_type, "samplerSource": "FromTextureAsset"}
        node = self.add("Material.TextureSample", "TextureSampleProperties", value)
        if coordinates is not None:
            self.link(coordinates, node, "Coordinates")
        return node

    def scalar_param(self, name, default):
        value = {"parameterName": name, "parameterId": self.make_id(self.name, "param", name),
                 "defaultValue": float(default)}
        return self.op("Material.ScalarParameter", "ScalarParameterProperties", value)

    def vector_param(self, name, rgb):
        value = {"parameterName": name, "parameterId": self.make_id(self.name, "param", name),
                 "defaultValue": {"r": rgb[0], "g": rgb[1], "b": rgb[2], "a": 1.0}}
        return self.add("Material.VectorParameter", "VectorParameterProperties", value)["RGB"]

    # 표면·출력
    def surface(self, shading_model, profile=None, **inputs):
        value = {"shadingModelOverride": shading_model}
        if profile is not None:
            value["subsurfaceProfile"] = {"assetId": profile, "expectedClass": "SubsurfaceProfile"}
        node = self.add("Material.SurfaceFromShadingModel", "SurfaceFromShadingModelProperties",
                        value)
        for pin, source in inputs.items():
            self.link(source, node, pin)
        self.link(node, self.output, "Surface")
        return node

    def out(self, **inputs):
        for pin, source in inputs.items():
            self.link(source, self.output, pin)

    def document(self, comment, properties):
        """머티리얼 소스의 글이다. 값이 None인 속성은 빼고 적는다(기본 usage를 뺄 때)."""
        props = {"usage.vertexInputs": "StaticMesh"}
        props.update(properties)
        props = {key: value for key, value in props.items() if value is not None}
        doc = {
            "format": "rocks.material-source", "formatVersion": 1, "properties": props,
            "graph": {
                "format": "rocks.graph-document", "formatVersion": 1, "domain": "Material",
                "documentFormatVersion": 1, "mainGraph": self.graph_id,
                "graphs": [{"id": self.graph_id, "role": "Main", "nodes": self.nodes,
                            "edges": self.edges, "comments": [], "bookmarks": []}],
            },
        }
        return "// " + comment + "\n" + json.dumps(doc, indent=2, ensure_ascii=False) + "\n"
