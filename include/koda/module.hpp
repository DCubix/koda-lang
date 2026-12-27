#pragma once

#include "value.hpp"
#include "object.hpp"

#include <expected>
#include <unordered_map>
#include <unordered_set>

namespace koda
{
class Module : public Object
{
public:
    explicit Module(Str name, Str path);

    const Str& GetName() const { return m_name; }
    const Str& GetPath() const { return m_path; }
    const std::unordered_map<Str, Value>& GetGlobals() const
    {
        return m_globals;
    }

    std::unordered_map<Str, Value>& GetGlobals() { return m_globals; }

    std::expected<void, Str> DefineGlobal(Str name, Value value, bool constant);
    bool IsConstant(const Str& name) const;

private:
    Str m_name, m_path;
    std::unordered_map<Str, Value> m_globals;
    std::unordered_set<Str> m_constGlobals{};
};
} // namespace koda
