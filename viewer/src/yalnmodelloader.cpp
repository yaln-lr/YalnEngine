#include "../include/yalnmodelloader.h"

#include <algorithm>

bool IYalnModelLoader::supports(const std::filesystem::path& path) const
{
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const auto& e : extensions())
    {
        if (ext == e)
        {
            return true;
        }
    }
    return false;
}

YalnModelManager& YalnModelManager::instance()
{
    static YalnModelManager manager;
    return manager;
}

void YalnModelManager::registerLoader(std::unique_ptr<IYalnModelLoader> loader)
{
    if (loader != nullptr)
    {
        m_loaders.push_back(std::move(loader));
    }
}

IYalnModelLoader* YalnModelManager::loaderFor(const std::filesystem::path& path) const
{
    // 逆序：后注册的优先（允许扩展名冲突时用更专业的加载器覆盖通用加载器）
    for (auto it = m_loaders.rbegin(); it != m_loaders.rend(); ++it)
    {
        if ((*it)->supports(path))
        {
            return it->get();
        }
    }
    return nullptr;
}

std::string YalnModelManager::fileDialogFilter() const
{
    std::string patterns;
    for (const auto& loader : m_loaders)
    {
        for (const auto& ext : loader->extensions())
        {
            if (!patterns.empty())
            {
                patterns += " ";
            }
            patterns += "*" + ext;
        }
    }
    if (patterns.empty())
    {
        return "所有文件 (*.*)";
    }
    return "模型文件 (" + patterns + ");;所有文件 (*.*)";
}
