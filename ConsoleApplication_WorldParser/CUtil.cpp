#include "CUtil.h"

#include "..\..\Json\json.h"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <regex>
#include <sstream>
#include <thread>

namespace WorldParser {

    // ─────────────────────────────────────────────────────────
    // 내부 헬퍼
    // ─────────────────────────────────────────────────────────

    // 컴포넌트로 취급할 Type 접미사 목록
    static bool isComponentType(const std::string& type) {
        // "~Component" 로 끝나는 모든 타입을 수집
        return type.size() > 9 &&
            type.compare(type.size() - 9, 9, "Component") == 0;
    }

    // 액터로 취급할 Type 접미사
    static bool isActorType(const std::string& type) {
        return type.size() > 5 &&
            type.compare(type.size() - 5, 5, "Actor") == 0;
    }

    static std::string extractName(const std::string& obj_name) {
        // "StaticMeshActor'World:Level.ActorName'" → "ActorName"
        static const std::regex re(R"('([^']+)')");
        std::smatch m;
        if (std::regex_search(obj_name, m, re)) {
            std::string full = m[1];
            auto pos = full.find_last_of(":.");
            return (pos != std::string::npos) ? full.substr(pos + 1) : full;
        }
        return obj_name;
    }

    static std::string safeStr(const Json::Value& j, const std::string& key,
        const std::string& def = "") {
        const Json::Value& v = j[key];
        return v.isString() ? v.asString() : def;
    }

    static double safeDouble(const Json::Value& j, const std::string& key,
        double def = 0.0) {
        const Json::Value& v = j[key];
        return v.isNumeric() ? v.asDouble() : def;
    }

    static Vec3 parseVec3(const Json::Value& j) {
        if (!j.isObject()) return {};
        return { safeDouble(j,"X"), safeDouble(j,"Y"), safeDouble(j,"Z") };
    }

    static Rotation parseRot(const Json::Value& j) {
        if (!j.isObject()) return {};
        return { safeDouble(j,"Pitch"), safeDouble(j,"Yaw"), safeDouble(j,"Roll") };
    }

    static Transform parseTf(const Json::Value& props) {
        Transform t;
        if (props.isMember("RelativeLocation"))
            t.location = parseVec3(props["RelativeLocation"]);
        if (props.isMember("RelativeRotation"))
            t.rotation = parseRot(props["RelativeRotation"]);
        if (props.isMember("RelativeScale3D")) {
            const auto& s = props["RelativeScale3D"];
            t.scale = { safeDouble(s,"X",1.0), safeDouble(s,"Y",1.0), safeDouble(s,"Z",1.0) };
        }
        return t;
    }

    // ─────────────────────────────────────────────────────────
    // parseCellFile
    // ─────────────────────────────────────────────────────────

    WorldStateParser::WorldStateParser(ParseOptions opts)
        : m_opts(std::move(opts)) {}

    void WorldStateParser::parseCellFile(const std::filesystem::path& path,
        WorldState& state) const {
        Json::Value data;
        {
            std::ifstream f(path);
            if (!f) {
                state.errors.push_back("[LOAD ERROR] " + path.filename().string() + ": 파일 열기 실패");
                return;
            }
            Json::CharReaderBuilder builder;
            builder["collectComments"] = false;
            std::string errs;
            if (!Json::parseFromStream(builder, f, &data, &errs)) {
                state.errors.push_back("[PARSE ERROR] " + path.filename().string() + ": " + errs);
                return;
            }
        }
        if (!data.isArray()) return;

        state.file_count++;
        const std::string cell_id = path.stem().string();
        std::string world_name = "Unknown";
        static const Json::Value NULL_VAL;

        // ── 패스 1: World 이름 파악 + 모든 오브젝트를 타입별로 색인 ──
        // index_by_name[ObjectName] = data 배열 인덱스
        std::unordered_map<std::string, int> index_by_name;

        for (Json::ArrayIndex i = 0; i < data.size(); ++i) {
            const Json::Value& obj = data[i];
            if (!obj.isObject()) continue;

            const std::string type = safeStr(obj, "Type");
            const std::string name = safeStr(obj, "Name");

            if (type == "World")
                world_name = safeStr(obj, "Name", "Unknown");

            if (!name.empty())
                index_by_name[name] = static_cast<int>(i);
        }

        auto& winfo = state.worlds[world_name];
        if (std::find(winfo.cells.begin(), winfo.cells.end(), cell_id) == winfo.cells.end())
            winfo.cells.push_back(cell_id);

        // ── 패스 2: 컴포넌트 수집 (Outer → 소속 액터 이름) ──
        // comp_map[actor_name] = list of ComponentRecord
        std::unordered_map<std::string, std::vector<ComponentRecord>> comp_map;

        for (Json::ArrayIndex i = 0; i < data.size(); ++i) {
            const Json::Value& obj = data[i];
            if (!obj.isObject()) continue;

            const std::string type = safeStr(obj, "Type");
            if (!isComponentType(type)) continue;

            // 소속 액터 이름: Outer.ObjectName 에서 추출
            const std::string outer_obj_name = safeStr(obj["Outer"], "ObjectName");
            const std::string owner_actor = extractName(outer_obj_name);

            const Json::Value& props = obj.isMember("Properties") ? obj["Properties"] : NULL_VAL;

            ComponentRecord cr;
            cr.comp_name = safeStr(obj, "Name");
            cr.comp_type = type;
            cr.owner_actor = owner_actor;
            cr.transform = parseTf(props);

            // StaticMesh 이름 (StaticMeshComponent 전용)
            if (props.isMember("StaticMesh") && props["StaticMesh"].isObject())
                cr.static_mesh = extractName(safeStr(props["StaticMesh"], "ObjectName"));

            // 콜리전 비활성화
            if (props.isMember("bRuntimeDisableCollision") &&
                props["bRuntimeDisableCollision"].isBool())
                cr.collision_disabled = props["bRuntimeDisableCollision"].asBool();

            comp_map[owner_actor].push_back(std::move(cr));
            state.comp_type_count[type]++;
        }

        // ── 패스 3: 액터 수집 ──
        for (Json::ArrayIndex i = 0; i < data.size(); ++i) {
            const Json::Value& obj = data[i];
            if (!obj.isObject()) continue;

            const std::string type = safeStr(obj, "Type");
            // WorldSettings 등 내부 오브젝트 제외, Actor 류만
            if (!isActorType(type)) continue;
            if (type == "WorldSettings") continue;

            const std::string actor_name = safeStr(obj, "Name");
            const Json::Value& props = obj.isMember("Properties") ? obj["Properties"] : NULL_VAL;

            ActorRecord rec;
            rec.actor_name = actor_name;
            rec.actor_type = type;
            rec.world_name = world_name;
            rec.level_cell = cell_id;
            rec.runtime_grid = safeStr(props, "RuntimeGrid");

            // Tags
            if (props.isMember("Tags") && props["Tags"].isArray())
                for (const auto& t : props["Tags"])
                    if (t.isString()) rec.tags.push_back(t.asString());

            // 소속 컴포넌트 연결
            auto it = comp_map.find(actor_name);
            if (it != comp_map.end()) {
                rec.components = std::move(it->second);
                comp_map.erase(it);
            }

            // RootComponent 판별 → world_transform 설정
            // props["RootComponent"].ObjectName 에서 컴포넌트 이름 추출
            std::string root_comp_name;
            if (props.isMember("RootComponent") && props["RootComponent"].isObject())
                root_comp_name = extractName(safeStr(props["RootComponent"], "ObjectName"));

            for (auto& cr : rec.components) {
                if (!root_comp_name.empty() && cr.comp_name == root_comp_name) {
                    cr.is_root = true;
                    rec.world_transform = cr.transform;
                }
            }
            // RootComponent 이름이 없으면 첫 번째 컴포넌트의 위치를 사용
            if (!rec.world_transform.has_value() && !rec.components.empty()) {
                rec.world_transform = rec.components[0].transform;
                rec.components[0].is_root = true;
            }

            // 메시/타입 통계
            const std::string mesh = rec.primary_mesh();
            state.mesh_count[mesh.empty() ? "__none__" : mesh]++;
            state.type_count[type]++;
            winfo.actor_count++;

            state.actors.push_back(std::move(rec));
        }
    }

    // ─────────────────────────────────────────────────────────
    // parseDirectory  (멀티스레드)
    // ─────────────────────────────────────────────────────────

    WorldState WorldStateParser::parseDirectory(const std::filesystem::path& dir) const {
        std::vector<std::filesystem::path> files;
        for (auto& e : std::filesystem::recursive_directory_iterator(dir))
            if (e.is_regular_file() && e.path().extension() == ".json")
                files.push_back(e.path());
        std::sort(files.begin(), files.end());

        std::cout << "  발견된 JSON 파일: " << files.size() << "개 → 파싱 중...\n";
        if (files.empty()) return {};

        const int workers = std::max(1, m_opts.num_workers);

        if ((int)files.size() > 50 && workers > 1) {
            std::vector<WorldState> ls(workers);
            std::atomic<int> idx{ 0 };

            auto fn = [&](int tid) {
                while (true) {
                    int i = idx.fetch_add(1, std::memory_order_relaxed);
                    if (i >= (int)files.size()) break;
                    parseCellFile(files[i], ls[tid]);
                }
                };
            std::vector<std::thread> threads;
            for (int t = 0; t < workers; ++t) threads.emplace_back(fn, t);
            for (auto& th : threads) th.join();

            WorldState merged;
            for (auto& s : ls) {
                merged.file_count += s.file_count;
                merged.actors.insert(merged.actors.end(), s.actors.begin(), s.actors.end());
                merged.errors.insert(merged.errors.end(), s.errors.begin(), s.errors.end());
                for (auto& [k, v] : s.mesh_count)      merged.mesh_count[k] += v;
                for (auto& [k, v] : s.type_count)      merged.type_count[k] += v;
                for (auto& [k, v] : s.comp_type_count) merged.comp_type_count[k] += v;
                for (auto& [wn, wi] : s.worlds) {
                    auto& mw = merged.worlds[wn];
                    mw.actor_count += wi.actor_count;
                    for (auto& c : wi.cells)
                        if (std::find(mw.cells.begin(), mw.cells.end(), c) == mw.cells.end())
                            mw.cells.push_back(c);
                }
            }
            return merged;
        }
        else {
            WorldState state;
            for (auto& f : files) parseCellFile(f, state);
            return state;
        }
    }

    // ─────────────────────────────────────────────────────────
    // 출력 헬퍼
    // ─────────────────────────────────────────────────────────

    static std::string rep(char c, int n) { return std::string(n, c); }

    static void printTransform(const Transform& t, const std::string& indent) {
        std::cout << std::fixed << std::setprecision(3);
        std::cout << indent << "Location : X=" << t.location.x
            << "  Y=" << t.location.y
            << "  Z=" << t.location.z << "\n";
        std::cout << indent << "Rotation : P=" << t.rotation.pitch
            << "  Y=" << t.rotation.yaw
            << "  R=" << t.rotation.roll << "\n";
        std::cout << indent << "Scale    : X=" << t.scale.x
            << "  Y=" << t.scale.y
            << "  Z=" << t.scale.z << "\n";
    }

    // ─────────────────────────────────────────────────────────
    // WorldStateReporter 구현
    // ─────────────────────────────────────────────────────────

    std::vector<const ActorRecord*> WorldStateReporter::applyFilters(
        const WorldState& state, const ParseOptions& opts)
    {
        auto toLower = [](std::string s) {
            std::transform(s.begin(), s.end(), s.begin(), ::tolower);
            return s;
            };
        std::string ft = toLower(opts.filter_type);
        std::string fm = toLower(opts.filter_mesh);

        std::vector<const ActorRecord*> result;
        for (auto& a : state.actors) {
            if (!ft.empty() && toLower(a.actor_type).find(ft) == std::string::npos) continue;
            if (!fm.empty() && toLower(a.primary_mesh()).find(fm) == std::string::npos) continue;
            result.push_back(&a);
        }
        return result;
    }

    void WorldStateReporter::printStats(const WorldState& state) {
        std::cout << rep('=', 70) << "\n  WORLD STATE STATS\n" << rep('=', 70) << "\n";
        std::cout << "  파싱 파일 수  : " << state.file_count << "\n";
        std::cout << "  총 액터 수    : " << state.actors.size() << "\n";

        // 컴포넌트 총계
        int total_comp = 0;
        for (auto& [k, v] : state.comp_type_count) total_comp += v;
        std::cout << "  총 컴포넌트 수: " << total_comp << "\n\n";

        // 월드별
        std::cout << rep('-', 70) << "\n  월드별 현황\n" << rep('-', 70) << "\n";
        for (auto& [wn, wi] : state.worlds)
            std::cout << "  [" << wn << "]  셀=" << wi.cells.size()
            << "  액터=" << wi.actor_count << "\n";
        std::cout << "\n";

        // 액터 타입별
        std::cout << rep('-', 70) << "\n  액터 타입별 통계\n" << rep('-', 70) << "\n";
        std::vector<std::pair<std::string, int>> tv(state.type_count.begin(), state.type_count.end());
        std::sort(tv.begin(), tv.end(), [](auto& a, auto& b) { return a.second > b.second; });
        for (auto& [t, cnt] : tv)
            std::cout << "  " << std::left << std::setw(44) << t
            << std::right << std::setw(6) << cnt << "개\n";
        std::cout << "\n";

        // 컴포넌트 타입별
        std::cout << rep('-', 70) << "\n  컴포넌트 타입별 통계\n" << rep('-', 70) << "\n";
        std::vector<std::pair<std::string, int>> cv(state.comp_type_count.begin(), state.comp_type_count.end());
        std::sort(cv.begin(), cv.end(), [](auto& a, auto& b) { return a.second > b.second; });
        for (auto& [t, cnt] : cv)
            std::cout << "  " << std::left << std::setw(44) << t
            << std::right << std::setw(6) << cnt << "개\n";
        std::cout << "\n";

        // 메시 상위 20
        std::cout << rep('-', 70) << "\n  StaticMesh 사용 빈도 (상위 20)\n" << rep('-', 70) << "\n";
        std::vector<std::pair<std::string, int>> mv(state.mesh_count.begin(), state.mesh_count.end());
        std::sort(mv.begin(), mv.end(), [](auto& a, auto& b) { return a.second > b.second; });
        int shown = 0;
        for (auto& [m, cnt] : mv) {
            if (++shown > 20) break;
            std::cout << "  " << std::left << std::setw(52) << m
                << std::right << std::setw(6) << cnt << "회\n";
        }
        std::cout << "\n";

        if (!state.errors.empty()) {
            std::cout << rep('-', 70) << "\n  오류\n" << rep('-', 70) << "\n";
            for (auto& e : state.errors) std::cout << "  " << e << "\n";
            std::cout << "\n";
        }
    }

    void WorldStateReporter::printActors(const WorldState& state, const ParseOptions& opts) {
        auto filtered = applyFilters(state, opts);
        std::cout << rep('-', 70) << "\n"
            << "  액터 목록 (" << filtered.size() << "개)"
            << "\n" << rep('-', 70) << "\n";

        for (auto* a : filtered) {
            std::cout << "\n  [" << a->world_name << "] "
                << a->actor_type << "  " << a->actor_name << "\n";
            std::cout << "    Cell  : " << a->level_cell << "\n";
            std::cout << "    Grid  : " << (a->runtime_grid.empty() ? "-" : a->runtime_grid) << "\n";
            std::cout << "    Mesh  : " << (a->primary_mesh().empty() ? "-" : a->primary_mesh()) << "\n";

            // 월드 위치 (RootComponent)
            if (a->world_transform.has_value()) {
                std::cout << "    [World Transform - RootComponent]\n";
                printTransform(*a->world_transform, "      ");
            }

            // 모든 컴포넌트 위치
            if (!a->components.empty()) {
                std::cout << "    [Components (" << a->components.size() << ")]\n";
                for (auto& cr : a->components) {
                    std::cout << "      " << cr.comp_type
                        << "  \"" << cr.comp_name << "\""
                        << (cr.is_root ? "  [ROOT]" : "") << "\n";
                    if (!cr.static_mesh.empty())
                        std::cout << "        Mesh      : " << cr.static_mesh << "\n";
                    std::cout << "        Collision : " << (cr.collision_disabled ? "Disabled" : "Enabled") << "\n";
                    printTransform(cr.transform, "        ");
                }
            }
        }
        std::cout << "\n";
    }

    void WorldStateReporter::printActorDetail(const ActorRecord& a) {
        std::cout << "\n" << rep('=', 70) << "\n";
        std::cout << "  액터 상세: " << a.actor_name << "\n";
        std::cout << rep('=', 70) << "\n";
        std::cout << "  Type  : " << a.actor_type << "\n";
        std::cout << "  World : " << a.world_name << "\n";
        std::cout << "  Cell  : " << a.level_cell << "\n";
        std::cout << "  Grid  : " << (a.runtime_grid.empty() ? "-" : a.runtime_grid) << "\n";

        std::string tags_str;
        for (size_t i = 0; i < a.tags.size(); ++i) { if (i) tags_str += ", "; tags_str += a.tags[i]; }
        std::cout << "  Tags  : " << (tags_str.empty() ? "-" : tags_str) << "\n";

        std::cout << "\n  [World Transform (RootComponent)]\n";
        if (a.world_transform.has_value())
            printTransform(*a.world_transform, "    ");
        else
            std::cout << "    (없음)\n";

        std::cout << "\n  [Components (" << a.components.size() << ")]\n";
        for (size_t i = 0; i < a.components.size(); ++i) {
            auto& cr = a.components[i];
            std::cout << "\n  " << rep('-', 60) << "\n";
            std::cout << "  [" << i + 1 << "] " << cr.comp_type
                << "  \"" << cr.comp_name << "\""
                << (cr.is_root ? "  ← ROOT" : "") << "\n";
            if (!cr.static_mesh.empty())
                std::cout << "      Mesh      : " << cr.static_mesh << "\n";
            std::cout << "      Collision : " << (cr.collision_disabled ? "Disabled" : "Enabled") << "\n";
            printTransform(cr.transform, "      ");
        }
        std::cout << "\n" << rep('=', 70) << "\n\n";
    }

    void WorldStateReporter::saveJson(const WorldState& state,
        const ParseOptions& opts,
        const std::filesystem::path& out_path) {
        auto filtered = applyFilters(state, opts);

        Json::Value out(Json::objectValue);
        out["summary"]["file_count"] = state.file_count;
        out["summary"]["total_actors"] = (int)state.actors.size();
        out["summary"]["filtered_actors"] = (int)filtered.size();

        for (auto& [wn, wi] : state.worlds) {
            out["worlds"][wn]["actor_count"] = wi.actor_count;
            Json::Value cells(Json::arrayValue);
            for (auto& c : wi.cells) cells.append(c);
            out["worlds"][wn]["cells"] = cells;
        }
        for (auto& [t, cnt] : state.type_count)      out["type_stats"][t] = cnt;
        for (auto& [t, cnt] : state.comp_type_count) out["comp_stats"][t] = cnt;
        for (auto& [m, cnt] : state.mesh_count)      out["mesh_stats"][m] = cnt;

        Json::Value actors_arr(Json::arrayValue);
        for (auto* a : filtered) {
            Json::Value aj(Json::objectValue);
            aj["actor_name"] = a->actor_name;
            aj["actor_type"] = a->actor_type;
            aj["world_name"] = a->world_name;
            aj["level_cell"] = a->level_cell;
            aj["runtime_grid"] = a->runtime_grid;
            aj["primary_mesh"] = a->primary_mesh();

            Json::Value tags_arr(Json::arrayValue);
            for (auto& tag : a->tags) tags_arr.append(tag);
            aj["tags"] = tags_arr;

            // world_transform
            if (a->world_transform.has_value()) {
                auto& t = *a->world_transform;
                aj["world_transform"]["location"]["X"] = t.location.x;
                aj["world_transform"]["location"]["Y"] = t.location.y;
                aj["world_transform"]["location"]["Z"] = t.location.z;
                aj["world_transform"]["rotation"]["Pitch"] = t.rotation.pitch;
                aj["world_transform"]["rotation"]["Yaw"] = t.rotation.yaw;
                aj["world_transform"]["rotation"]["Roll"] = t.rotation.roll;
                aj["world_transform"]["scale"]["X"] = t.scale.x;
                aj["world_transform"]["scale"]["Y"] = t.scale.y;
                aj["world_transform"]["scale"]["Z"] = t.scale.z;
            }

            // components
            Json::Value comps(Json::arrayValue);
            for (auto& cr : a->components) {
                Json::Value cj(Json::objectValue);
                cj["comp_name"] = cr.comp_name;
                cj["comp_type"] = cr.comp_type;
                cj["static_mesh"] = cr.static_mesh;
                cj["is_root"] = cr.is_root;
                cj["collision_disabled"] = cr.collision_disabled;
                auto& t = cr.transform;
                cj["transform"]["location"]["X"] = t.location.x;
                cj["transform"]["location"]["Y"] = t.location.y;
                cj["transform"]["location"]["Z"] = t.location.z;
                cj["transform"]["rotation"]["Pitch"] = t.rotation.pitch;
                cj["transform"]["rotation"]["Yaw"] = t.rotation.yaw;
                cj["transform"]["rotation"]["Roll"] = t.rotation.roll;
                cj["transform"]["scale"]["X"] = t.scale.x;
                cj["transform"]["scale"]["Y"] = t.scale.y;
                cj["transform"]["scale"]["Z"] = t.scale.z;
                comps.append(cj);
            }
            aj["components"] = comps;
            actors_arr.append(aj);
        }
        out["actors"] = actors_arr;

        Json::Value errs(Json::arrayValue);
        for (auto& e : state.errors) errs.append(e);
        out["errors"] = errs;

        Json::StreamWriterBuilder writer;
        writer["indentation"] = "  ";
        std::ofstream f(out_path);
        f << Json::writeString(writer, out);
        std::cout << "  -> JSON 저장 완료: " << out_path.string()
            << "  (" << filtered.size() << "개 액터)\n";
    }

} // namespace WorldParser