#pragma once

#include <string>
#include <vector>
#include <map>
#include <unordered_map>
#include <optional>
#include <filesystem>

namespace WorldParser {

    // ─────────────────────────────────────────────────────────
    // 기본 수학 타입
    // ─────────────────────────────────────────────────────────

    struct Vec3 {
        double x = 0.0, y = 0.0, z = 0.0;
    };

    struct Rotation {
        double pitch = 0.0, yaw = 0.0, roll = 0.0;
    };

    struct Transform {
        Vec3     location;
        Rotation rotation;
        Vec3     scale = { 1.0, 1.0, 1.0 };
    };

    // ─────────────────────────────────────────────────────────
    // 컴포넌트 레코드
    //   - 모든 *Component 타입을 공통으로 표현
    //   - 액터의 RootComponent 포함
    // ─────────────────────────────────────────────────────────

    struct ComponentRecord {
        std::string comp_name;          // 오브젝트 이름 (예: StaticMeshComponent0)
        std::string comp_type;          // 타입 (예: StaticMeshComponent, PointLightComponent …)
        std::string owner_actor;        // 소속 액터 이름 (Outer 기준)
        std::string static_mesh;        // StaticMeshComponent 전용, 없으면 공백
        Transform   transform;          // RelativeLocation/Rotation/Scale3D
        bool        collision_disabled = false;
        bool        is_root = false; // 액터의 RootComponent 여부
    };

    // ─────────────────────────────────────────────────────────
    // 액터 레코드
    //   - 액터 자체 정보 + 소속 컴포넌트 목록
    // ─────────────────────────────────────────────────────────

    struct ActorRecord {
        std::string              actor_name;
        std::string              actor_type;
        std::string              world_name;
        std::string              level_cell;
        std::string              runtime_grid;
        std::vector<std::string> tags;

        // 월드 위치 = RootComponent 의 Transform
        std::optional<Transform>            world_transform;

        // 이 액터에 속한 모든 컴포넌트
        std::vector<ComponentRecord>        components;

        // 편의 접근: 첫 번째 StaticMesh 이름 (없으면 빈 문자열)
        std::string primary_mesh() const {
            for (auto& c : components)
                if (!c.static_mesh.empty()) return c.static_mesh;
            return {};
        }
    };

    // ─────────────────────────────────────────────────────────
    // 월드 정보 / 전체 상태
    // ─────────────────────────────────────────────────────────

    struct WorldInfo {
        std::vector<std::string> cells;
        int actor_count = 0;
    };

    struct ParseOptions {
        std::string filter_type;
        std::string filter_mesh;
        int         num_workers = 4;
    };

    struct WorldState {
        std::map<std::string, WorldInfo>     worlds;
        std::vector<ActorRecord>             actors;
        std::unordered_map<std::string, int> mesh_count;   // mesh → 사용 횟수
        std::unordered_map<std::string, int> type_count;   // actor type → 개수
        std::unordered_map<std::string, int> comp_type_count; // comp type → 개수
        std::vector<std::string>             errors;
        int                                  file_count = 0;
    };

    // ─────────────────────────────────────────────────────────
    // 파서
    // ─────────────────────────────────────────────────────────

    class WorldStateParser {
    public:
        explicit WorldStateParser(ParseOptions opts = {});

        WorldState parseDirectory(const std::filesystem::path& dir) const;
        void       parseCellFile(const std::filesystem::path& path,
            WorldState& state) const;
    private:
        ParseOptions m_opts;
    };

    // ─────────────────────────────────────────────────────────
    // 출력 / 저장
    // ─────────────────────────────────────────────────────────

    class WorldStateReporter {
    public:
        // 통계 전용 (액터 상세 없음)
        static void printStats(const WorldState& state);

        // 액터 목록 + 위치 (필터 적용)
        static void printActors(const WorldState& state, const ParseOptions& opts);

        // 액터 한 건 상세 (컴포넌트 위치 전체 포함)
        static void printActorDetail(const ActorRecord& actor);

        // JSON 저장
        static void saveJson(const WorldState& state,
            const ParseOptions& opts,
            const std::filesystem::path& out_path);

    private:
        static std::vector<const ActorRecord*> applyFilters(
            const WorldState& state, const ParseOptions& opts);
    };

} // namespace WorldParser