#pragma once
#include "bubble/scene/entity.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
// How a script's entities are told in bytes that go to another machine,
// where the same one may have another number and another path. A service of
// a world that has a network; without one, and for an entity it does not
// know, bytes keep the path, as a save does.
class EntityNames
{
public:
    // Leads a name: no path begins so.
    static constexpr char cMark = '#';

    virtual ~EntityNames() = default;
    virtual opt<string> TryNameOf( Entity entity ) const = 0;
    // Entity::Null for one that is not here any more.
    virtual Entity Find( string_view name ) const = 0;
};
}
