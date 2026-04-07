#include "CUtil.h"



std::mutex g_mutex;

static std::string MakeKey(const std::string& outer, const std::string& name)
{
    return ((outer.empty()) ? name : (outer + "." + name));
}




static Transform ParseLocal(const Json::Value& props)
{
    Transform t;
    if (props.isMember("RelativeLocation"))
    {
        t.Loc.x = props["RelativeLocation"]["X"].asFloat();
        t.Loc.y = props["RelativeLocation"]["Y"].asFloat();
        t.Loc.z = props["RelativeLocation"]["Z"].asFloat();
    }

    if (props.isMember("RelativeRotation"))
    {
        t.Rot.x = XMConvertToRadians(props["RelativeRotation"]["Pitch"].asFloat());
        t.Rot.y = XMConvertToRadians(props["RelativeRotation"]["Yaw"].asFloat());
        t.Rot.z = XMConvertToRadians(props["RelativeRotation"]["Roll"].asFloat());
    }

    if (props.isMember("RelativeScale3D"))
    {
        t.Scale.x = props["RelativeScale3D"]["X"].asFloat();
        t.Scale.y = props["RelativeScale3D"]["Y"].asFloat();
        t.Scale.z = props["RelativeScale3D"]["Z"].asFloat();
    }
    return t;
}

// ------------------------------------------------------------
// Local Matrix: S * R * T (UE 방식 그대로 유지)
// ------------------------------------------------------------
static XMMATRIX BuildLocalMatrix(const Transform& t)
{
    XMMATRIX S = XMMatrixScaling(t.Scale.x, t.Scale.y, t.Scale.z);
    XMMATRIX R =
        XMMatrixRotationZ(t.Rot.z) *
        XMMatrixRotationY(t.Rot.y) *
        XMMatrixRotationX(t.Rot.x);

    XMMATRIX T = XMMatrixTranslation(t.Loc.x, t.Loc.y, t.Loc.z);
    return S * R * T;
}

// ------------------------------------------------------------
// 재귀 월드 계산 + 중복 계산 방지 + 무한 루프 차단
// ------------------------------------------------------------
static XMMATRIX ComputeWorldMatrixRecursive(ParsedObject* obj)
{
    if (!obj)                       return XMMatrixIdentity();
    if (obj->bWorldComputed)        return XMLoadFloat4x4(&obj->CachedWorld);

    XMMATRIX local = BuildLocalMatrix(ParseLocal(obj->Properties));

    // 2) Parent 존재하면 → Parent의 월드와 곱함
    XMMATRIX world = local;

    if (obj->Parent)
    {
        XMMATRIX parentWorld = ComputeWorldMatrixRecursive(obj->Parent);
        world = XMMatrixMultiply(local, parentWorld);
    }

    world = UEToDX(world);

    // 4) 저장 + 캐싱
    XMStoreFloat4x4(&obj->CachedWorld, world);
    obj->bWorldComputed = true;

    return world;
}

XMFLOAT3 GetWorldPositionDX(ParsedObject* obj)
{
    XMFLOAT4X4 mat = {};
    XMStoreFloat4x4(&mat, ComputeWorldMatrixRecursive(obj));
    return XMFLOAT3(mat._41, mat._42, mat._43);
}



static std::unordered_map<std::string, std::unique_ptr<ParsedObject>> gObjectMap;

ParsedObject* ParseSingleObject(const Json::Value& objJson)
{
    auto obj = std::make_unique<ParsedObject>();

    obj->Type = objJson["Type"].asString();
    obj->Name = objJson["Name"].asString();
    obj->Class = objJson["Class"].asString();

    if (objJson.isMember("Outer") && objJson["Outer"].isMember("ObjectName"))
        obj->OuterName = objJson["Outer"]["ObjectName"].asString();

    if (objJson.isMember("Properties"))
    {
        obj->Properties = objJson["Properties"];

    }

    if (obj->Properties.isMember("StaticMeshComponent"))
    {
        std::string comp = obj->Properties["StaticMeshComponent"]["ObjectName"].asString();
        obj->ComponentNames.push_back(comp);
    }

    if (obj->Properties.isMember("RootComponent"))
    {
        std::string root = obj->Properties["RootComponent"]["ObjectName"].asString();
        obj->ComponentNames.push_back(root);
    }

    if (obj->Properties.isMember("Components"))
    {
        for (auto& comp : obj->Properties["Components"])
        {
            std::string compName = comp["ObjectName"].asString();
            obj->ComponentNames.push_back(compName);
        }
    }

    std::string key = MakeKey(obj->OuterName, obj->Name);

    ParsedObject* result = obj.get();
    gObjectMap[key] = std::move(obj);

    return result;
}

void BuildHierarchy()
{
    for (auto& pair : gObjectMap)
    {
        ParsedObject* obj = pair.second.get();

        if (obj->OuterName.empty())
            continue;

        auto it = gObjectMap.find(obj->OuterName);
        if (it != gObjectMap.end())
        {
            ParsedObject* parent = it->second.get();
            obj->Parent = parent;
            parent->Children.push_back(obj);
        }
    }
}

void PrintObjectPositions()
{
    for (auto& pair : gObjectMap)
    {
        ParsedObject* obj = pair.second.get();

        if (obj->Properties.isMember("RelativeLocation"))
        {
            float x = obj->Properties["RelativeLocation"]["X"].asFloat();
            float y = obj->Properties["RelativeLocation"]["Y"].asFloat();
            float z = obj->Properties["RelativeLocation"]["Z"].asFloat();

            std::cout << "Object: " << pair.first << "\n";
            std::cout << "  Location: (" << x << ", " << y << ", " << z << ")\n";
        }
    }
}

