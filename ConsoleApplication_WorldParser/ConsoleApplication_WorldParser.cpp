#include "CUtil.h"


void ProcessFolder(const std::string& path);


int main()
{
    ProcessFolder("D:\\Project\\Gemini\\FModel\\Output\\Exports\\Client\\Content\\Aki\\Map\\Level\\WP\\DianDaoTa\\WP_DianDaoTa2\\_Generated_\\0");
}

extern std::mutex g_mutex;


void ProcessFolder(const std::string& path)
{
    CThreadPool* pThreadPool = CThreadPool::Create();
    std::map<std::string, tagLevelData> jsonMap;
    std::cout << "Load File " << endl;

    std::atomic<int> fileCount = 0;
    for (auto& file : fs::directory_iterator(path))
    {
        if (file.path().extension() != ".json")
            continue;

        fileCount++;
        pThreadPool->Push_Job([&, file]()
            {
                std::ifstream ifs(file.path());
                Json::Value* root = new Json::Value();
                ifs >> (*root);

				std::string name = file.path().filename().string();
				const size_t dot = name.rfind('.');
                if(std::string::npos != dot)    name = name.substr(0, dot);

                {
					std::lock_guard<std::mutex> lock(g_mutex);
                    jsonMap.insert({ name, {.root = root,.actors = {}} });
                }
                fileCount--;
            });
    }

    while (fileCount)           std::this_thread::sleep_for(std::chrono::milliseconds(100));
    SafeDelete(pThreadPool);
    fileCount = 0;


    std::map<std::string, tagLevelData> levelMap;
    for (auto& pair : jsonMap)    
    {
        fileCount++;
        pThreadPool->Push_Job([&]()
            {
                ParseObject(*pair.second.root, pair.second.actors);
                fileCount--;
                {
                    delete pair.second.root;
                    pair.second.root = nullptr;
                }
            });
    }


    std::cout << "Build Hierarchy" << endl;

    std::map<std::string, Obj*> levelMap;



    std::cout << "Compute Transform" << endl;


    for (auto& [name, obj] : objMap)
    {
        if (obj->attachParentName.empty())
        {
            ComputeWorld(*obj);
        }
    }

    Json::Value saveRoot(Json::arrayValue);
    std::cout << "Save Data" << endl;

    for (auto& [name, pObj] : objMap)
    {
        if (false == pObj->isStaticMesh)
            continue;

        Json::Value entrie(Json::objectValue);
        Json::Value mat(Json::objectValue);
        DirectX::XMFLOAT4X4 saveMatData = pObj->world;


		mat["_11"] = saveMatData._11; mat["_12"] = saveMatData._12; mat["_13"] = saveMatData._13; mat["_14"] = saveMatData._14;
		mat["_21"] = saveMatData._21; mat["_22"] = saveMatData._22; mat["_23"] = saveMatData._23; mat["_24"] = saveMatData._24;
		mat["_31"] = saveMatData._31; mat["_32"] = saveMatData._32; mat["_33"] = saveMatData._33; mat["_34"] = saveMatData._34;
		mat["_41"] = saveMatData._41; mat["_42"] = saveMatData._42; mat["_43"] = saveMatData._43; mat["_44"] = saveMatData._44;
        entrie["Transform"] = mat;

        entrie["Name"] = pObj->name;
        entrie["Path"] = pObj->path;

        saveRoot.append(entrie);

        delete pObj;

    }
    objMap.clear();

    Json::StreamWriterBuilder builder;
    builder["indentation"] = "    ";
    Json::StreamWriter* writer(builder.newStreamWriter());
    std::ofstream outputFileStream("D:\\Project\\Gemini\\FModel\\CalculateActors.json");

    if (!outputFileStream.is_open())
    {
        outputFileStream.close();
        SafeDelete(writer);
        return;
    }
    writer->write(saveRoot, &outputFileStream);
    outputFileStream.close();
    SafeDelete(writer);

}

