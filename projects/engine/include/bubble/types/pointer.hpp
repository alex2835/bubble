#pragma once
#include <memory>

namespace bubble
{
template <typename T>
using Ref = std::shared_ptr<T>;

template <typename T>
using WeakRef = std::weak_ptr<T>;

template <typename T>
using Scope = std::unique_ptr<T>;
// Owning what a C library frees by a function of its own: Free, called with it.
template <typename T, typename Free>
using ScopeWith = std::unique_ptr<T, Free>;

using std::enable_shared_from_this;
using std::static_pointer_cast;

template <typename T, typename... Args>
Ref<T> CreateRef( Args&&... args )
{
    return std::make_shared<T>( std::forward<Args>( args )... );
}

template <typename T, typename... Args>
Scope<T> CreateScope( Args&&... args )
{
    return std::make_unique<T>( std::forward<Args>( args )... );
}
}
