#include <windows.h>
#include <directxmath.h>
#include <string>
#include <unordered_map>
#include <vector>
#include <fstream>
#include <json/json.h> // jsoncpp header

using namespace DirectX;

// 언리얼 엔진의 트랜스폼 데이터를 저장하는 구조체
struct UETransform {
    XMFLOAT3 Translation = { 0.0f, 0.0f, 0.0f };
    XMFLOAT3 Rotation = { 0.0f, 0.0f, 0.0f }; // Pitch, Yaw, Roll (Degrees)
    XMFLOAT3 Scale = { 1.0f, 1.0f, 1.0f };
};

// JSON에서 파싱된 개별 객체 정보
struct UEObject {
    std::string ObjectPath;
    std::string ParentPath;
    UETransform LocalTransform;
};

class UEWorldMatrixCalculator {
public:
    std::unordered_map<std::string, UEObject> ObjectMap;
    std::unordered_map<std::string, XMMATRIX> WorldMatrixCache;

    /**
     * jsoncpp를 사용하여 FModel JSON 파일을 로드하고 파싱합니다.
     */
    bool LoadFromFile(const std::string& filePath) {
        std::ifstream file(filePath);
        if (!file.is_open()) return false;

        Json::Value root;
        Json::CharReaderBuilder builder;
        std::string errs;

        if (!Json::parseFromStream(builder, file, &root, &errs)) {
            return false;
        }

        // FModel JSON은 보통 배열 형태입니다.
        if (!root.isArray()) return false;

        // 1차 패스: 모든 객체의 기본 정보와 자신의 경로를 등록
        // FModel은 각 객체의 고유 경로를 명시하지 않는 경우가 많으므로, 
        // 외부 참조에서 사용하는 "Path.Index" 형태를 추적하기 위해 인덱스를 활용합니다.
        std::string basePackagePath = "";
        for (const auto& item : root) {
            if (item["Type"].asString() == "World") {
                basePackagePath = item["Package"].asString();
                break;
            }
        }

        for (int i = 0; i < (int)root.size(); ++i) {
            const Json::Value& item = root[i];
            UEObject obj;
            
            // 고유 경로 생성 (예: BasePath.0, BasePath.1 ...)
            obj.ObjectPath = basePackagePath + "." + std::to_string(i);

            if (item.isMember("Properties")) {
                const Json::Value& props = item["Properties"];

                // Translation
                if (props.isMember("RelativeLocation")) {
                    obj.LocalTransform.Translation.x = props["RelativeLocation"]["X"].asFloat();
                    obj.LocalTransform.Translation.y = props["RelativeLocation"]["Y"].asFloat();
                    obj.LocalTransform.Translation.z = props["RelativeLocation"]["Z"].asFloat();
                }

                // Rotation (Pitch, Yaw, Roll)
                if (props.isMember("RelativeRotation")) {
                    obj.LocalTransform.Rotation.x = props["RelativeRotation"]["Pitch"].asFloat();
                    obj.LocalTransform.Rotation.y = props["RelativeRotation"]["Yaw"].asFloat();
                    obj.LocalTransform.Rotation.z = props["RelativeRotation"]["Roll"].asFloat();
                }

                // Scale
                if (props.isMember("RelativeScale3D")) {
                    obj.LocalTransform.Scale.x = props["RelativeScale3D"]["X"].asFloat();
                    obj.LocalTransform.Scale.y = props["RelativeScale3D"]["Y"].asFloat();
                    obj.LocalTransform.Scale.z = props["RelativeScale3D"]["Z"].asFloat();
                }

                // Parent (AttachParent)
                if (props.isMember("AttachParent")) {
                    obj.ParentPath = props["AttachParent"]["ObjectPath"].asString();
                }
            }

            ObjectMap[obj.ObjectPath] = obj;
        }

        return true;
    }

    XMMATRIX ComputeLocalMatrix(const UETransform& transform) {
        XMMATRIX mScale = XMMatrixScaling(transform.Scale.x, transform.Scale.y, transform.Scale.z);

        float pitchRad = XMConvertToRadians(transform.Rotation.x);
        float yawRad   = XMConvertToRadians(transform.Rotation.y);
        float rollRad  = XMConvertToRadians(transform.Rotation.z);

        // UE Rotation Order: Yaw -> Pitch -> Roll (Rz * Ry * Rx)
        XMMATRIX mRot = XMMatrixRotationZ(yawRad) * 
                        XMMatrixRotationY(pitchRad) * 
                        XMMatrixRotationX(rollRad);

        XMMATRIX mTrans = XMMatrixTranslation(transform.Translation.x, transform.Translation.y, transform.Translation.z);

        return mScale * mRot * mTrans;
    }

    XMMATRIX GetWorldMatrix(const std::string& objectPath) {
        if (WorldMatrixCache.find(objectPath) != WorldMatrixCache.end()) {
            return WorldMatrixCache[objectPath];
        }

        if (ObjectMap.find(objectPath) == ObjectMap.end()) {
            return XMMatrixIdentity();
        }

        const UEObject& obj = ObjectMap[objectPath];
        XMMATRIX localMatrix = ComputeLocalMatrix(obj.LocalTransform);

        XMMATRIX worldMatrix;
        if (!obj.ParentPath.empty() && ObjectMap.find(obj.ParentPath) != ObjectMap.end()) {
            XMMATRIX parentWorldMatrix = GetWorldMatrix(obj.ParentPath);
            worldMatrix = localMatrix * parentWorldMatrix;
        } else {
            worldMatrix = localMatrix;
        }

        WorldMatrixCache[objectPath] = worldMatrix;
        return worldMatrix;
    }
};

