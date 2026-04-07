#pragma once
#include <iostream>
#include <fstream>
#include <vector>
#include <list>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <filesystem>
#include <algorithm>
#include <Windows.h>
#include "..\\..\\Json\\ThreadPool.h"
#include "..\\..\\Json\\json.h"
#include <cstdlib>
#include <strsafe.h>
#include <DirectXMath.h>

using namespace std;
using namespace DirectX;
namespace fs = std::filesystem;


template<typename T>
void SafeDelete(T& writer)
{
	if (writer == nullptr)	return;
	delete writer;
	writer = nullptr;
}


using Vec3 = DirectX::XMFLOAT3;
using Quat = DirectX::XMFLOAT4;


extern std::unordered_map<std::string, std::unique_ptr<ParsedObject>> gObjectMap;

// ------------------------------------------------------------
// UE → DX 변환 매트릭스
// ------------------------------------------------------------
static XMMATRIX UEToDX(const XMMATRIX& m)
{
    static const XMMATRIX C(
        0, 0, 1, 0,
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 0, 1
    );
    return XMMatrixMultiply(m, C);
}

// ------------------------------------------------------------
// JSON → Transform
// ------------------------------------------------------------
struct Transform
{
    XMFLOAT3 Loc{ 0,0,0 };
    XMFLOAT3 Rot{ 0,0,0 };  // Pitch, Yaw, Roll (rad)
    XMFLOAT3 Scale{ 1,1,1 };
};

struct ParsedObject
{
    std::string Type;
    std::string Name;
    std::string Class;
    std::string OuterName;
    Json::Value Properties;
    std::string meshName;

    ParsedObject* Parent = nullptr;
    std::vector<ParsedObject*> Children;

    std::vector<std::string> ComponentNames;

    // ---- 월드 캐싱 ----
    bool bWorldComputed = false;
    XMFLOAT4X4 CachedWorld = { 1,0,0,0,
                               0,1,0,0,
                               0,0,1,0,
                               0,0,0,1 };
};

struct tagLevelData
{
    Json::Value* root;
    std::map<std::string, ParsedObject*> actors;
};

static Transform ParseLocal(const Json::Value& props);

static XMMATRIX BuildLocalMatrix(const Transform& t);

static XMMATRIX ComputeWorldMatrixRecursive(ParsedObject* obj);
void ParseObject(Json::Value& root, std::map<std::string, ParsedObject*>& actors);