#include "koda/native_binder.hpp"

namespace koda
{
ModuleBuilder& ModuleBuilder::RawFn(Str name, Opt<u8> arity, NativeCallback cb)
{
    m_target.DefineGlobal(
        name, MakeObject<NativeFunction>(name, std::move(cb), arity), true
    );
    return *this;
}
} // namespace koda
