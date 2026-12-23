#include "bubble/scripts/component_reference.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/app.hpp"
#include <glm/trigonometric.hpp>

namespace bubble
{
namespace
{
// "animation_graph" -> "animation graph".
string Spaced( string_view name )
{
    string spaced( name );
    ranges::replace( spaced, '_', ' ' );
    return spaced;
}

// "colliders" -> "Colliders", as the editor heads a category.
string Title( string_view name )
{
    string title = Spaced( name );
    if ( not title.empty() and title[0] >= 'a' and title[0] <= 'z' )
        title[0] = static_cast<char>( title[0] - 'a' + 'A' );
    return title;
}

// "column,row" -> "`column`, `row`".
string Choices( string_view names )
{
    string out;
    while ( not names.empty() )
    {
        const size_t comma = names.find( ',' );
        out += format( "{}`{}`", out.empty() ? "" : ", ", names.substr( 0, comma ) );
        names = comma == string_view::npos ? string_view() : names.substr( comma + 1 );
    }
    return out;
}

string TypeWords( const ValueType& type, const FieldInfo& info )
{
    switch ( type.mKind )
    {
        case ValueKind::Bool: return "on or off";
        case ValueKind::Number: return info.Has( FieldInfo::Angle ) ? "angle" : "number";
        case ValueKind::Integer: return "whole number";
        case ValueKind::Text: return "text";
        case ValueKind::Vec3: return info.Has( FieldInfo::Angle ) ? "three angles" : "vector";
        case ValueKind::Color: return "color";
        case ValueKind::Name: return info.mChoices ? Choices( info.mChoices ) : "name";
        case ValueKind::Asset: return info.mAssetKind ? format( "{} asset", Spaced( info.mAssetKind ) ) : "asset"s;
        case ValueKind::Entity: return "entity";
        case ValueKind::List: return format( "list, each a {}", TypeWords( *type.mElement, info ) );
        case ValueKind::Record: return "record";
        case ValueKind::Any: return "values by name";
    }
    return {};
}

string NumberWords( f64 number, const FieldInfo& info )
{
    return info.Has( FieldInfo::Angle ) ? format( "{:.4g}°", glm::degrees( number ) ) : format( "{:.4g}", number );
}

// A default as a table's cell has it; nothing for what is empty.
string ValueWords( const Value& value, const FieldInfo& info )
{
    if ( const auto onMaybe = value.TryAs<bool>() )
        return *onMaybe ? "on" : "off";
    if ( const auto numberMaybe = value.TryAs<f64>() )
        return NumberWords( *numberMaybe, info );
    if ( const auto textMaybe = value.TryAs<Text>() )
        return textMaybe->String().empty() ? string() : format( "`{}`", textMaybe->String() );
    if ( const auto nameMaybe = value.TryAs<Name>() )
        return format( "`{}`", nameMaybe->ToString() );
    if ( const auto vectorMaybe = value.TryAs<vec3>() )
        return format( "{}, {}, {}", NumberWords( vectorMaybe->x, info ), NumberWords( vectorMaybe->y, info ),
                       NumberWords( vectorMaybe->z, info ) );
    if ( const auto colorMaybe = value.TryAs<Color>() )
        return format( "{:.4g}, {:.4g}, {:.4g}, {:.4g}", colorMaybe->mR, colorMaybe->mG, colorMaybe->mB,
                       colorMaybe->mA );
    return {};
}

// A component's members beyond its fields, as bubble.d.luau declares them,
// without its indent.
string ScriptMembers( const ScriptApi& api, Name component )
{
    string out;
    for ( const ScriptApi::Extension& extension : api.Extensions() )
    {
        if ( extension.mComponent != component )
            continue;
        string_view rest = extension.mDeclaration;
        while ( not rest.empty() )
        {
            const size_t end = min( rest.find( '\n' ), rest.size() );
            string_view line = rest.substr( 0, end );
            line.remove_prefix( min( line.find_first_not_of( ' ' ), line.size() ) );
            out += format( "{}\n", line );
            rest.remove_prefix( min( end + 1, rest.size() ) );
        }
    }
    return out;
}

void WriteComponent( const Reflection& reflection, const ScriptApi& api, const ComponentTypes::Type& type, string& out )
{
    out += format( "### {}\n\n", type.mName.ToString() );
    if ( const char* note = Reflection::InfoOf( type.mType ).mNote )
        out += format( "{}.\n\n", note );

    // The defaults are what one just added has.
    const auto madeMaybe = reflection.TryToValue( type.mType.construct() );
    const Value::Record defaults =
        madeMaybe and madeMaybe->TryAs<Value::Record>() ? *madeMaybe->TryAs<Value::Record>() : Value::Record();
    out += "| Field | Type | Default | What it is |\n| --- | --- | --- | --- |\n";
    reflection.ForEachField( type.mType, [&]( Name name, const MetaField& field ) {
        const auto declared = ranges::find( type.mValueType.mFields, name, &ValueTypeField::mName );
        const FieldInfo& info = Reflection::InfoOf( field );
        if ( declared == type.mValueType.mFields.end() or info.Has( FieldInfo::Hidden ) )
            return;
        const auto found = ranges::find( defaults, name, &ValueField::mName );
        out += format( "| `{}` | {} | {} | {} |\n", name.ToString(), TypeWords( declared->mType, info ),
                       found == defaults.end() ? string() : ValueWords( found->mValue, info ),
                       info.mTooltip ? info.mTooltip : "" );
    } );
    if ( const string members = ScriptMembers( api, type.mName ); not members.empty() )
        out += format( "\nIn scripts besides:\n\n```\n{}```\n", members );
    out += "\n";
}
}

string WriteComponentReference( App& app )
{
    string out = "# Components\n\n"
                 "Written by the engine from its own descriptions, the ones the inspector shows:\n"
                 "do not edit. How to use them is in the [guides](README.md).\n\n"
                 "Angles are degrees here and in the editor, radians in scripts and files.\n"
                 "Colors are red, green, blue and alpha, from 0 to 1.\n";

    const ScriptApi api = CollectScriptApi( app );
    vector<string> categories;
    for ( const ComponentTypes::Type& type : app.GetComponentTypes().All() )
        if ( not ranges::contains( categories, type.mCategory ) )
            categories.push_back( type.mCategory );
    for ( const string& category : categories )
    {
        out += format( "\n## {}\n\n", Title( category ) );
        for ( const ComponentTypes::Type& type : app.GetComponentTypes().All() )
            if ( type.mCategory == category )
                WriteComponent( app.GetReflection(), api, type, out );
        out.pop_back();
    }

    out += "\n## Callbacks\n\nWhat the engine calls in an entity's script, besides `on_start( self )`,\n"
           "`on_fixed_update( self, dt )`, `on_update( self, dt )` and `on_destroy( self )`:\n\n";
    for ( const ScriptApi::Callback& callback : api.Callbacks() )
        out += format( "- `{}`\n", callback.mSignature );
    return out;
}
}
