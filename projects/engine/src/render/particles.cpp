#include "bubble/render/particles.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
constexpr f32 cTurn = 6.2831853f;
// A frame longer than this - a level just loaded, a window dragged - is
// taken as one this long.
constexpr f32 cLongest = 0.1f;
// An entity farther from where it was a frame ago was put there, rather
// than having flown: no trail between.
constexpr f32 cJump = 10.0f;

// Evenly over the part of a sphere within `spread` of +Y.
vec3 WayUp( Random& random, f32 spread )
{
    const f32 y = random.Range( cos( clamp( spread, 0.0f, cTurn * 0.5f ) ), 1.0f );
    const f32 around = random.Float() * cTurn;
    const f32 out = sqrt( max( 1.0f - y * y, 0.0f ) );
    return vec3( cos( around ) * out, y, sin( around ) * out );
}

vec3 PlaceIn( Random& random, const Particles& particles )
{
    if ( particles.mShape == "box"_n )
    {
        // One after another: the order arguments are worked out in is the
        // compiler's own.
        const f32 x = random.Range( -0.5f, 0.5f );
        const f32 y = random.Range( -0.5f, 0.5f );
        const f32 z = random.Range( -0.5f, 0.5f );
        return vec3( x, y, z ) * particles.mShapeSize;
    }
    if ( particles.mShape == "sphere"_n )
    {
        const vec3 way = WayUp( random, cTurn * 0.5f );
        return way * pow( random.Float(), 1.0f / 3.0f ) * 0.5f * particles.mShapeSize;
    }
    return vec3( 0.0f );
}

// `value` and up to a share of it more or less.
f32 Spread( Random& random, f32 value, f32 share )
{
    return value * ( 1.0f + random.Range( -1.0f, 1.0f ) * clamp( share, 0.0f, 1.0f ) );
}

vec3 Turned( const mat4& world, vec3 direction )
{
    const vec3 turned( world * vec4( direction, 0.0f ) );
    const f32 length = glm::length( turned );
    return length > 0.0f ? turned / length : direction;
}
}

ParticleWorld::Particle ParticleWorld::Born( System& system, const Particles& particles, const mat4& world )
{
    Random& random = system.mRandom;
    const vec3 place = PlaceIn( random, particles );
    const vec3 way = WayUp( random, particles.mSpread );
    const f32 speed = Spread( random, particles.mSpeed, particles.mSpeedSpread );
    const f32 lifetime = max( Spread( random, particles.mLifetime, particles.mLifetimeSpread ), 0.01f );
    const f32 turn = particles.mSpin != 0.0f ? random.Float() * cTurn : 0.0f;
    const f32 spin = particles.mSpin * random.Range( -1.0f, 1.0f );
    return Particle{ .mPosition = particles.mFollow ? place : vec3( world * vec4( place, 1.0f ) ),
                     .mVelocity = ( particles.mFollow ? way : Turned( world, way ) ) * speed,
                     .mAge = 0,
                     .mLifetime = lifetime,
                     .mTurn = turn,
                     .mSpin = spin };
}

void ParticleWorld::Bear( System& system, const Particles& particles, const mat4& world, f32 dt )
{
    const size_t most = static_cast<size_t>( max( particles.mMost, 0 ) );
    const auto born = [&]( f32 ago ) {
        if ( system.mAlive.size() >= most )
            return;
        Particle particle = Born( system, particles, world );
        // Born on the way here from where the entity was a frame ago, as
        // many as it was then: no clumps behind a fast one.
        if ( not particles.mFollow and system.mWasAt )
            if ( const vec3 back = *system.mWasAt - vec3( world[3] ); glm::length( back ) < cJump )
                particle.mPosition += back * ( dt > 0.0f ? ago / dt : 0.0f );
        particle.mPosition += particle.mVelocity * ago;
        particle.mAge = ago;
        if ( particle.mAge < particle.mLifetime )
            system.mAlive.push_back( particle );
    };
    for ( ; system.mAsked > 0; --system.mAsked )
        born( 0.0f );

    if ( not particles.mPlaying )
    {
        system.mBegun = false;
        return;
    }
    const bool ended = particles.mDuration > 0.0f and system.mPlayed >= particles.mDuration;
    // A document shows what it is like, over again once it is all gone.
    if ( not system.mBegun or ( ended and mWorld.Editing() and system.mAlive.empty() ) )
    {
        system.mBegun = true;
        system.mPlayed = 0;
        system.mOwed = 0;
        for ( i32 i = 0; i < particles.mBurst; ++i )
            born( 0.0f );
    }
    if ( particles.mDuration > 0.0f )
        dt = min( dt, max( particles.mDuration - system.mPlayed, 0.0f ) );
    system.mPlayed += dt;
    const f32 rate = max( particles.mRate, 0.0f );
    system.mOwed += rate * dt;
    // No more than there is room for, however many are asked.
    for ( size_t i = 0; system.mOwed >= 1.0f and i <= most; ++i )
    {
        system.mOwed -= 1.0f;
        born( min( system.mOwed / rate, dt ) );
    }
    system.mOwed = min( system.mOwed, 1.0f );
}

void ParticleWorld::Move( System& system, const Particles& particles, f32 dt )
{
    const f32 kept = exp( -max( particles.mDrag, 0.0f ) * dt );
    for ( Particle& particle : system.mAlive )
    {
        particle.mAge += dt;
        particle.mVelocity = particle.mVelocity * kept + particles.mAcceleration * dt;
        particle.mPosition += particle.mVelocity * dt;
        particle.mTurn += particle.mSpin * dt;
    }
    erase_if( system.mAlive, []( const Particle& particle ) { return particle.mAge >= particle.mLifetime; } );
}

void ParticleWorld::Show( const System& system,
                          const Particles& particles,
                          const mat4& world,
                          Entity entity,
                          RenderScene& scene )
{
    if ( system.mAlive.empty() )
        return;
    RenderParticleGroup group{ .mEntity = entity,
                               .mTexture = system.mTexture,
                               .mFirst = static_cast<u32>( scene.mParticles.size() ),
                               .mCount = static_cast<u32>( system.mAlive.size() ),
                               .mGlow = particles.mGlow,
                               .mLit = particles.mLit,
                               .mMin = vec3( numeric_limits<f32>::max() ),
                               .mMax = vec3( -numeric_limits<f32>::max() ) };
    const vec4 from = ToLinear( particles.mColorStart );
    const vec4 to = ToLinear( particles.mColorEnd );
    const i32 columns = max( particles.mColumns, 1 );
    const i32 rows = max( particles.mRows, 1 );
    for ( const Particle& particle : system.mAlive )
    {
        const f32 share = clamp( particle.mAge / particle.mLifetime, 0.0f, 1.0f );
        vec4 color = glm::mix( from, to, share );
        color = vec4( vec3( color ) * particles.mIntensity, color.a );
        if ( particles.mFadeIn > 0.0f )
            color.a *= min( share / particles.mFadeIn, 1.0f );
        const i32 frame = min( static_cast<i32>( share * static_cast<f32>( columns * rows ) ), columns * rows - 1 );
        const vec2 cell( 1.0f / static_cast<f32>( columns ), 1.0f / static_cast<f32>( rows ) );
        const vec2 corner = vec2( static_cast<f32>( frame % columns ), static_cast<f32>( frame / columns ) ) * cell;
        const vec3 position = particles.mFollow ? vec3( world * vec4( particle.mPosition, 1.0f ) ) : particle.mPosition;
        const vec3 velocity = particles.mFollow ? vec3( world * vec4( particle.mVelocity, 0.0f ) ) : particle.mVelocity;
        const f32 size = max( glm::mix( particles.mSizeStart, particles.mSizeEnd, share ), 0.0f );
        const vec3 stretch = velocity * particles.mStretch;
        scene.mParticles.push_back( RenderParticle{ .mPosition = position,
                                                    .mSize = size,
                                                    .mColor = color,
                                                    .mStretch = stretch,
                                                    .mTurn = particle.mTurn,
                                                    .mUv = vec4( corner, corner + cell ) } );
        const vec3 reach( size + glm::length( stretch ) );
        group.mMin = glm::min( group.mMin, position - reach );
        group.mMax = glm::max( group.mMax, position + reach );
    }
    scene.mParticleGroups.push_back( std::move( group ) );
}

void ParticleWorld::Emit( Entity entity, u32 count )
{
    if ( not mWorld.GetScene().Has<Particles>( entity ) )
        throw logic_error( "ParticleWorld::Emit: the entity has no particles" );
    mSystems[entity].mAsked += count;
}

u32 ParticleWorld::Count( Entity entity ) const
{
    const auto found = mSystems.find( entity );
    return found != mSystems.end() ? static_cast<u32>( found->second.mAlive.size() ) : 0;
}

void ParticleWorld::Advance( f32 dt, RenderScene& scene )
{
    BUBBLE_PROFILE_ZONE();
    dt = mWorld.Paused() ? 0.0f : clamp( dt, 0.0f, cLongest );
    const Scene& data = mWorld.GetScene();
    erase_if( mSystems, [&]( const auto& system ) {
        return not data.Alive( system.first ) or not data.Has<Particles>( system.first );
    } );
    data.ForEach<Particles>( [&]( Entity entity, const Particles& particles ) {
        const auto [found, added] = mSystems.try_emplace( entity );
        System& system = found->second;
        // Its own numbers, not the world's: what is drawn has no say in what
        // the game does.
        if ( added )
            system.mRandom = Random( static_cast<u32>( entity ) );
        if ( system.mTextureId != particles.mTexture )
        {
            system.mTextureId = particles.mTexture;
            system.mTexture =
                particles.mTexture ? mAssets.Load<TextureAsset>( particles.mTexture ) : AssetRef<TextureAsset>();
        }
        const auto worldMaybe = data.TryGet<WorldTransform>( entity );
        const mat4 world = worldMaybe ? worldMaybe->mMatrix : mat4( 1.0f );
        if ( dt > 0.0f )
        {
            Move( system, particles, dt );
            Bear( system, particles, world, dt );
            system.mWasAt = vec3( world[3] );
        }
        Show( system, particles, world, entity, scene );
    } );
}
}
