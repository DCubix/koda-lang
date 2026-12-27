#include "koda/module.hpp"
#include "fmt/format.h"

namespace koda
{
Module::Module(Str name, Str path)
    : Object(ObjectType::Module), m_name(std::move(name)),
      m_path(std::move(path))
{
}

std::expected<void, Str> Module::DefineGlobal(
    Str name, Value value, bool constant
)
{
    auto it = m_globals.find(name);
    if (it != m_globals.end())
        return std::unexpected(
            fmt::format("Global variable '{}' is already defined.", name)
        );
    else
    {
        m_globals.emplace(name, value);
        if (constant)
            m_constGlobals.emplace(name);
    }
    return {};
}

bool Module::IsConstant(const Str& name) const
{
    return m_constGlobals.contains(name);
}

} // namespace koda
