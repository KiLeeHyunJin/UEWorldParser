#include "CUtil.h"

#include <algorithm>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace WorldParser;

// ─────────────────────────────────────────────────────────
// 유틸
// ─────────────────────────────────────────────────────────

static std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    size_t e = s.find_last_not_of(" \t\r\n");
    return (b == std::string::npos) ? "" : s.substr(b, e - b + 1);
}

static std::vector<std::string> split(const std::string& s) {
    std::istringstream iss(s);
    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) tokens.push_back(tok);
    return tokens;
}

static std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), ::tolower);
    return s;
}

static std::string joinArgs(const std::vector<std::string>& args, size_t from) {
    std::string r;
    for (size_t i = from; i < args.size(); ++i) { if (i > from) r += " "; r += args[i]; }
    return r;
}

// ─────────────────────────────────────────────────────────
// 도움말
// ─────────────────────────────────────────────────────────

static void printHelp() {
    std::cout << R"(
+--------------------+--------------------------------------------+
|  load <dir>        |  JSON 셀 파일 디렉토리 로드                |
|  reload            |  현재 디렉토리 재로드                      |
+--------------------+--------------------------------------------+
|  stats             |  통계 (액터/컴포넌트 타입, 메시 빈도 등)   |
|  worlds            |  월드 목록                                 |
|  actors            |  액터 목록 + 모든 컴포넌트 위치 출력       |
|  meshes [n]        |  메시 빈도 상위 n개 (기본 20)              |
+--------------------+--------------------------------------------+
|  filter type <t>   |  액터 타입 필터  (예: filter type Static)  |
|  filter mesh <m>   |  메시 이름 필터  (예: filter mesh SM_Inv)  |
|  filter clear      |  필터 초기화                               |
|  filter show       |  현재 필터 확인                            |
+--------------------+--------------------------------------------+
|  find <keyword>    |  액터 이름/메시/태그 키워드 검색           |
|  actor <name>      |  특정 액터 상세 (컴포넌트 위치 전부 출력)  |
|  cell <cell_id>    |  특정 셀의 액터 + 위치 목록                |
|  pos <name>        |  키워드 매칭 액터의 위치만 요약 출력       |
+--------------------+--------------------------------------------+
|  save <path>       |  현재 상태(필터 적용)를 JSON으로 저장      |
|  workers <n>       |  병렬 워커 수 변경 (기본 4)                |
+--------------------+--------------------------------------------+
|  help              |  이 도움말                                 |
|  quit / exit       |  종료                                      |
+--------------------+--------------------------------------------+
)";
}

// ─────────────────────────────────────────────────────────
// 세션 상태
// ─────────────────────────────────────────────────────────

struct Session {
    WorldState   state;
    ParseOptions opts;
    std::string  loaded_dir;
    bool         loaded = false;
};

// ─────────────────────────────────────────────────────────
// 명령 처리
// ─────────────────────────────────────────────────────────

static void cmdLoad(Session& ses, const std::string& dir_str) {
    if (dir_str.empty()) { std::cout << "  사용법: load <디렉토리>\n"; return; }
    if (!std::filesystem::is_directory(dir_str)) {
        std::cout << "  [오류] 디렉토리를 찾을 수 없습니다: " << dir_str << "\n";
        return;
    }
    ses.loaded_dir = dir_str;
    ses.state = WorldState{};
    WorldStateParser parser(ses.opts);
    ses.state = parser.parseDirectory(dir_str);
    ses.loaded = true;

    int total_comp = 0;
    for (auto& [k, v] : ses.state.comp_type_count) total_comp += v;
    std::cout << "  로드 완료 -- 파일 " << ses.state.file_count
        << "개 / 액터 " << ses.state.actors.size()
        << "개 / 컴포넌트 " << total_comp << "개\n";
}

static void cmdStats(const Session& ses) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    WorldStateReporter::printStats(ses.state);
}

static void cmdWorlds(const Session& ses) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    std::cout << "\n  -- 월드 목록 --\n";
    for (auto& [wn, wi] : ses.state.worlds)
        std::cout << "  [" << wn << "]  셀=" << wi.cells.size()
        << "  액터=" << wi.actor_count << "\n";
    std::cout << "\n";
}

static void cmdActors(const Session& ses) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    WorldStateReporter::printActors(ses.state, ses.opts);
}

static void cmdMeshes(const Session& ses, int top_n) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    std::vector<std::pair<std::string, int>> vec(
        ses.state.mesh_count.begin(), ses.state.mesh_count.end());
    std::sort(vec.begin(), vec.end(), [](auto& a, auto& b) { return a.second > b.second; });
    std::cout << "\n  -- StaticMesh 사용 빈도 (상위 " << top_n << ") --\n";
    int i = 0;
    for (auto& [mesh, cnt] : vec) {
        if (++i > top_n) break;
        std::cout << "  " << std::setw(3) << i << ".  "
            << std::left << std::setw(50) << mesh
            << std::right << std::setw(5) << cnt << "회\n";
    }
    std::cout << "\n";
}

static void cmdFilter(Session& ses, const std::vector<std::string>& args) {
    if (args.size() < 2) {
        std::cout << "  사용법: filter type <t>  |  filter mesh <m>  |  filter clear  |  filter show\n";
        return;
    }
    std::string sub = toLower(args[1]);
    if (sub == "clear") {
        ses.opts.filter_type.clear(); ses.opts.filter_mesh.clear();
        std::cout << "  필터 초기화 완료\n";
    }
    else if (sub == "show") {
        std::cout << "  filter_type : " << (ses.opts.filter_type.empty() ? "(없음)" : ses.opts.filter_type) << "\n";
        std::cout << "  filter_mesh : " << (ses.opts.filter_mesh.empty() ? "(없음)" : ses.opts.filter_mesh) << "\n";
    }
    else if (sub == "type" && args.size() >= 3) {
        ses.opts.filter_type = args[2];
        std::cout << "  filter_type = \"" << ses.opts.filter_type << "\" 설정됨\n";
    }
    else if (sub == "mesh" && args.size() >= 3) {
        ses.opts.filter_mesh = args[2];
        std::cout << "  filter_mesh = \"" << ses.opts.filter_mesh << "\" 설정됨\n";
    }
    else {
        std::cout << "  알 수 없는 filter 하위 명령.\n";
    }
}

static void cmdFind(const Session& ses, const std::string& keyword) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    if (keyword.empty()) { std::cout << "  사용법: find <키워드>\n"; return; }

    std::string kw = toLower(keyword);
    int found = 0;
    std::cout << "\n  -- 검색: \"" << keyword << "\" --\n";
    for (auto& a : ses.state.actors) {
        bool hit = toLower(a.actor_name).find(kw) != std::string::npos
            || toLower(a.primary_mesh()).find(kw) != std::string::npos
            || toLower(a.world_name).find(kw) != std::string::npos;
        if (!hit) for (auto& t : a.tags)
            if (toLower(t).find(kw) != std::string::npos) { hit = true; break; }
        if (!hit) for (auto& cr : a.components)
            if (toLower(cr.comp_type).find(kw) != std::string::npos ||
                toLower(cr.static_mesh).find(kw) != std::string::npos) {
                hit = true; break;
            }
        if (!hit) continue;
        ++found;
        std::cout << "  [" << a.world_name << "] " << a.actor_type
            << "  " << a.actor_name << "\n";
        if (a.world_transform.has_value()) {
            auto& loc = a.world_transform->location;
            std::cout << std::fixed << std::setprecision(2);
            std::cout << "    Loc: X=" << loc.x << "  Y=" << loc.y << "  Z=" << loc.z << "\n";
        }
        std::cout << "    Mesh: " << (a.primary_mesh().empty() ? "-" : a.primary_mesh())
            << "  Cell: " << a.level_cell << "\n\n";
    }
    if (found == 0) std::cout << "  결과 없음\n";
    else            std::cout << "  총 " << found << "개 검색됨\n";
    std::cout << "\n";
}

static void cmdActor(const Session& ses, const std::string& name) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    if (name.empty()) { std::cout << "  사용법: actor <액터이름(부분일치)>\n"; return; }
    std::string kw = toLower(name);
    bool found = false;
    for (auto& a : ses.state.actors) {
        if (toLower(a.actor_name).find(kw) == std::string::npos) continue;
        found = true;
        WorldStateReporter::printActorDetail(a);
    }
    if (!found) std::cout << "  \"" << name << "\" 에 해당하는 액터를 찾을 수 없습니다.\n\n";
}

static void cmdCell(const Session& ses, const std::string& cell_id) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    if (cell_id.empty()) { std::cout << "  사용법: cell <cell_id>\n"; return; }
    std::string kw = toLower(cell_id);
    int found = 0;
    std::cout << "\n  -- 셀: " << cell_id << " --\n";
    for (auto& a : ses.state.actors) {
        if (toLower(a.level_cell).find(kw) == std::string::npos) continue;
        ++found;
        std::cout << "  " << a.actor_type << "  " << a.actor_name << "\n";
        if (a.world_transform.has_value()) {
            auto& loc = a.world_transform->location;
            std::cout << std::fixed << std::setprecision(2);
            std::cout << "    Loc: X=" << loc.x << "  Y=" << loc.y << "  Z=" << loc.z << "\n";
        }
        std::cout << "    컴포넌트 " << a.components.size() << "개\n";
    }
    if (found == 0) std::cout << "  해당 셀을 찾을 수 없습니다.\n";
    else            std::cout << "\n  총 " << found << "개 액터\n";
    std::cout << "\n";
}

// pos: 위치 요약만 빠르게 출력
static void cmdPos(const Session& ses, const std::string& keyword) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    if (keyword.empty()) { std::cout << "  사용법: pos <키워드>\n"; return; }
    std::string kw = toLower(keyword);
    int found = 0;
    std::cout << "\n  -- 위치 요약: \"" << keyword << "\" --\n";
    std::cout << std::left << std::setw(50) << "  Actor"
        << "  " << std::setw(12) << "X"
        << std::setw(12) << "Y"
        << std::setw(12) << "Z" << "\n";
    std::cout << "  " << std::string(86, '-') << "\n";
    for (auto& a : ses.state.actors) {
        if (toLower(a.actor_name).find(kw) == std::string::npos &&
            toLower(a.primary_mesh()).find(kw) == std::string::npos) continue;
        ++found;
        std::cout << std::fixed << std::setprecision(1);
        if (a.world_transform.has_value()) {
            auto& loc = a.world_transform->location;
            std::cout << std::left << std::setw(50) << ("  " + a.actor_name)
                << "  " << std::right << std::setw(12) << loc.x
                << std::setw(12) << loc.y
                << std::setw(12) << loc.z << "\n";
        }
        else {
            std::cout << std::left << std::setw(50) << ("  " + a.actor_name)
                << "  (위치 없음)\n";
        }
    }
    if (found == 0) std::cout << "  결과 없음\n";
    std::cout << "\n";
}

static void cmdSave(const Session& ses, const std::string& path) {
    if (!ses.loaded) { std::cout << "  먼저 load <dir> 를 실행하세요.\n"; return; }
    if (path.empty()) { std::cout << "  사용법: save <파일경로.json>\n"; return; }
    WorldStateReporter::saveJson(ses.state, ses.opts, path);
}

static void cmdWorkers(Session& ses, const std::string& val) {
    try {
        int n = std::stoi(val);
        if (n < 1) throw std::invalid_argument("");
        ses.opts.num_workers = n;
        std::cout << "  workers = " << n << " 설정됨\n";
    }
    catch (...) { std::cout << "  올바른 숫자를 입력하세요.\n"; }
}

// ─────────────────────────────────────────────────────────
// REPL 루프
// ─────────────────────────────────────────────────────────

int main() {
    std::cout << "\n"
        << "  ============================================================\n"
        << "   UE5 World Partition State Parser  --  Interactive CLI\n"
        << "   도움말: help    종료: quit\n"
        << "  ============================================================\n\n";

    Session ses;

    while (true) {
        if (ses.loaded) {
            int total_comp = 0;
            for (auto& [k, v] : ses.state.comp_type_count) total_comp += v;
            std::cout << "[" << std::filesystem::path(ses.loaded_dir).filename().string()
                << " | " << ses.state.actors.size() << " actors"
                << " | " << total_comp << " comps] > ";
        }
        else {
            std::cout << "[no data] > ";
        }

        std::string line;
        if (!std::getline(std::cin, line)) break;
        line = trim(line);
        if (line.empty()) continue;

        auto args = split(line);
        std::string cmd = toLower(args[0]);

        if (cmd == "quit" || cmd == "exit") { std::cout << "  종료합니다.\n"; break; }
        else if (cmd == "help")    printHelp();
        else if (cmd == "load")    cmdLoad(ses, joinArgs(args, 1));
        else if (cmd == "reload") { if (ses.loaded_dir.empty()) std::cout << "  디렉토리 없음\n"; else cmdLoad(ses, ses.loaded_dir); }
        else if (cmd == "stats")   cmdStats(ses);
        else if (cmd == "worlds")  cmdWorlds(ses);
        else if (cmd == "actors")  cmdActors(ses);
        else if (cmd == "meshes") { int n = 20; if (args.size() >= 2) { try { n = std::stoi(args[1]); } catch (...) {} } cmdMeshes(ses, n); }
        else if (cmd == "filter")  cmdFilter(ses, args);
        else if (cmd == "find")    cmdFind(ses, joinArgs(args, 1));
        else if (cmd == "actor")   cmdActor(ses, joinArgs(args, 1));
        else if (cmd == "cell")    cmdCell(ses, joinArgs(args, 1));
        else if (cmd == "pos")     cmdPos(ses, joinArgs(args, 1));
        else if (cmd == "save")    cmdSave(ses, joinArgs(args, 1));
        else if (cmd == "workers") cmdWorkers(ses, args.size() >= 2 ? args[1] : "");
        else std::cout << "  알 수 없는 명령: " << cmd << "  ('help' 로 명령어 목록 확인)\n";
    }
    return 0;
}