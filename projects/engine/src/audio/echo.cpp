#include "echo.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
namespace
{
constexpr f32 cSpeedOfSound = 343.0f;
// The delays against the way from wall to wall: no two a multiple of
// another, or their answers would fall together and ring.
constexpr f32 cLengths[] = { 0.613f, 0.727f, 0.839f, 0.947f, 1.069f, 1.213f, 1.381f, 1.567f };
// Shorter than this, eight of them are heard as a tone; longer, as steps.
constexpr f32 cShortest = 0.012f;
constexpr f32 cLongest = 0.07f;
// The first answers: when, in ways from wall to wall, how loud and how much
// to the left.
constexpr f32 cTapTimes[] = { 0.52f, 0.71f, 0.97f, 1.23f, 1.58f, 1.99f };
constexpr f32 cTapGains[] = { 0.6f, 0.52f, 0.42f, 0.33f, 0.24f, 0.17f };
constexpr f32 cTapLeft[] = { 0.8f, 0.25f, 0.6f, 0.1f, 0.9f, 0.4f };
// Their share of the echo's energy.
constexpr f32 cTapShare = 0.25f;
// Seconds of the diffusers, for the left ear and the right.
constexpr f32 cDiffused[2][3] = { { 0.0048f, 0.0036f, 0.0127f }, { 0.0053f, 0.0033f, 0.0118f } };
constexpr f32 cDiffusion = 0.6f;
// Where mBright is measured, and what is let into a room from under.
constexpr f32 cHigh = 5000.0f;
constexpr f32 cLow = 90.0f;
// Two of the delays swim by so many seconds, so often a second: what is left
// of their ringing is not at one pitch.
constexpr f32 cSwim = 0.00016f;
constexpr f32 cSwims = 0.7f;
// Another room when it is so many times as large, or as small.
constexpr f32 cOther = 1.3f;
// Seconds a tank takes to begin or stop to hear.
constexpr f32 cOver = 0.06f;
// How fast the loudest in a tank is forgotten, e times so often a second.
constexpr f32 cForgets = 17.0f;

f32 WayOf( const EchoSound& sound )
{
    return clamp( sound.mMeters / cSpeedOfSound, cShortest, cLongest );
}
}

void EchoTank::Ring::Fit( u32 longest )
{
    u32 size = 1;
    while ( size <= longest )
        size *= 2;
    mSamples.assign( size, 0.0f );
    mMask = size - 1;
}

void EchoTank::Ring::Clear()
{
    ranges::fill( mSamples, 0.0f );
}

EchoTank::EchoTank( u32 sampleRate ) : mRate( static_cast<f32>( sampleRate ) )
{
    // All of it now: the audio thread asks for no memory.
    const auto samples = [&]( f32 seconds ) { return static_cast<u32>( seconds * mRate ) + 4; };
    for ( u32 ear = 0; ear < 2; ++ear )
    {
        mBefore[ear].Fit( samples( cLongest * cTapTimes[cTaps - 1] ) );
        for ( u32 at = 0; at < cDiffusers; ++at )
        {
            mDiffusers[ear][at].mLength = samples( cDiffused[ear][at] );
            mDiffusers[ear][at].mRing.Fit( mDiffusers[ear][at].mLength );
        }
    }
    for ( u32 line = 0; line < cLines; ++line )
        mLines[line].mRing.Fit( samples( cLongest * cLengths[line] + cSwim * 2.0f ) );
}

void EchoTank::Clear()
{
    for ( u32 ear = 0; ear < 2; ++ear )
    {
        mBefore[ear].Clear();
        for ( Diffuser& diffuser : mDiffusers[ear] )
            diffuser.mRing.Clear();
        mLow[ear] = 0;
    }
    for ( Line& line : mLines )
    {
        line.mRing.Clear();
        line.mHeld = 0;
    }
    mPeak = 0;
}

void EchoTank::Begin( const EchoSound& sound )
{
    Clear();
    const f32 way = WayOf( sound );
    // Odd: no two of them share a two.
    for ( u32 line = 0; line < cLines; ++line )
        mLines[line].mLength = static_cast<u32>( way * cLengths[line] * mRate ) | 1u;
    for ( u32 tap = 0; tap < cTaps; ++tap )
        mTaps[tap] = max( static_cast<u32>( way * cTapTimes[tap] * mRate ), 1u );
    mWait = static_cast<u32>( way * 0.4f * mRate );
    Last( sound );
}

void EchoTank::Last( const EchoSound& sound )
{
    const f32 seconds = max( sound.mSeconds, 0.05f );
    const f32 high = seconds * clamp( sound.mBright, 0.05f, 1.0f );
    const f32 turn = cos( 2.0f * glm::pi<f32>() * min( cHigh, mRate * 0.4f ) / mRate );
    f32 kept = 0;
    for ( Line& line : mLines )
    {
        const f32 length = static_cast<f32>( line.mLength ) / mRate;
        line.mKeep = pow( 10.0f, -3.0f * length / seconds );
        // One pole, as much under the low at cHigh as the high dies sooner.
        const f32 ratio = pow( 10.0f, -3.0f * length / high ) / line.mKeep;
        const f32 square = ratio * ratio;
        if ( square > 0.9999f )
            line.mDull = 0;
        else
        {
            const f32 half = ( 1.0f - square * turn ) / ( 1.0f - square );
            line.mDull = half - sqrt( max( half * half - 1.0f, 0.0f ) );
        }
        kept += line.mKeep * line.mKeep / static_cast<f32>( cLines );
    }
    // What goes round and round adds up: a long echo is as much sound as a
    // short one, spread thinner.
    mLoud = sqrt( ( 1.0f - kept ) / max( kept, 1e-6f ) * 0.5f * ( 1.0f - cTapShare ) );
}

void EchoTank::Add( span<const f32> in, span<f32> out )
{
    f32 tapEnergy = 0;
    for ( const f32 gain : cTapGains )
        tapEnergy += gain * gain;
    const f32 tapLoud = sqrt( cTapShare / tapEnergy );
    const f32 lowKeep = exp( -2.0f * glm::pi<f32>() * cLow / mRate );
    const f32 turnStep = 2.0f * glm::pi<f32>() * cSwims / mRate;
    f32 peak = 0;
    for ( size_t frame = 0; frame + 1 < in.size(); frame += 2 )
    {
        const u32 now = mNow++;
        f32 answer[2] = { 0, 0 };
        f32 spread[2];
        for ( u32 ear = 0; ear < 2; ++ear )
        {
            // Without its lowest: a room makes a boom of it.
            const f32 sample = in[frame + ear];
            peak = max( peak, abs( sample ) );
            mLow[ear] = sample + ( mLow[ear] - sample ) * lowKeep;
            mBefore[ear].Put( now, sample - mLow[ear] );
            f32 going = mBefore[ear].Back( now, mWait );
            for ( Diffuser& diffuser : mDiffusers[ear] )
            {
                const f32 late = diffuser.mRing.Back( now, diffuser.mLength );
                const f32 fed = going - cDiffusion * late;
                diffuser.mRing.Put( now, fed );
                going = late + cDiffusion * fed;
            }
            spread[ear] = going * 0.5f;
        }
        for ( u32 tap = 0; tap < cTaps; ++tap )
        {
            const f32 left = mBefore[0].Back( now, mTaps[tap] );
            const f32 right = mBefore[1].Back( now, mTaps[tap] );
            const f32 share = cTapLeft[tap];
            answer[0] += tapLoud * cTapGains[tap] * ( left * share + right * ( 1.0f - share ) );
            answer[1] += tapLoud * cTapGains[tap] * ( right * share + left * ( 1.0f - share ) );
        }

        mTurn += turnStep;
        if ( mTurn > 2.0f * glm::pi<f32>() )
            mTurn -= 2.0f * glm::pi<f32>();
        const f32 swim = ( 1.0f + sin( mTurn ) ) * cSwim * mRate;
        f32 heard[cLines];
        for ( u32 at = 0; at < cLines; ++at )
        {
            Line& line = mLines[at];
            f32 late = 0;
            if ( at == 2 or at == 5 )
            {
                const f32 more = at == 2 ? swim : 2.0f * cSwim * mRate - swim;
                const auto whole = static_cast<u32>( more );
                const f32 part = more - static_cast<f32>( whole );
                late = glm::mix( line.mRing.Back( now, line.mLength + whole ),
                                 line.mRing.Back( now, line.mLength + whole + 1 ), part );
            }
            else
                late = line.mRing.Back( now, line.mLength );
            line.mHeld = late + ( line.mHeld - late ) * line.mDull;
            heard[at] = line.mHeld * line.mKeep;
        }
        // Each to its own side, every other one upside down: the ears hear
        // two echoes, not one.
        answer[0] += mLoud * ( heard[0] - heard[1] + heard[2] - heard[3] + heard[4] - heard[5] + heard[6] - heard[7] );
        answer[1] += mLoud * ( heard[0] + heard[1] - heard[2] - heard[3] + heard[4] + heard[5] - heard[6] - heard[7] );
        // Hadamard's matrix, by halves.
        for ( u32 step = 1; step < cLines; step *= 2 )
            for ( u32 block = 0; block < cLines; block += step * 2 )
                for ( u32 at = block; at < block + step; ++at )
                {
                    const f32 first = heard[at];
                    const f32 second = heard[at + step];
                    heard[at] = first + second;
                    heard[at + step] = first - second;
                }
        constexpr f32 cUnit = 0.35355339f;
        for ( u32 at = 0; at < cLines; ++at )
        {
            const f32 fed = heard[at] * cUnit + spread[at % 2];
            mLines[at].mRing.Put( now, fed );
            peak = max( peak, abs( fed ) );
        }
        out[frame] += answer[0];
        out[frame + 1] += answer[1];
    }
    // Forgotten slower than the longest way through it: what is on its way to
    // the walls is in no line yet.
    mPeak = max( peak, mPeak * exp( -cForgets * static_cast<f32>( in.size() / 2 ) / mRate ) );
}

Echo::Echo( u32 sampleRate )
    : mRate( static_cast<f32>( sampleRate ) ),
      mTanks{ EchoTank( sampleRate ), EchoTank( sampleRate ) }
{
    // More than a device asks for at once; a longer block is answered in
    // pieces.
    mFed.resize( 2048 );
}

void Echo::Forget()
{
    for ( u32 at = 0; at < 2; ++at )
    {
        mTanks[at].Clear();
        mHears[at] = 0;
    }
    mMeters = 0;
}

void Echo::Answer( const EchoSound& sound, span<const f32> in, span<f32> out )
{
    ranges::fill( out, 0.0f );
    if ( in.size() > mFed.size() )
    {
        for ( size_t at = 0; at < in.size(); at += mFed.size() )
        {
            const size_t piece = min( mFed.size(), in.size() - at );
            Answer( sound, in.subspan( at, piece ), out.subspan( at, piece ) );
        }
        return;
    }
    const bool answers = sound.mLevel > 1e-4f and sound.mSeconds > 0.0f;
    if ( answers )
    {
        const f32 ratio = mMeters > 0.0f ? sound.mMeters / mMeters : cOther * 2.0f;
        const u32 other = 1 - mActive;
        if ( ( ratio > cOther or ratio < 1.0f / cOther ) and mHears[other] <= 0.0f and mTanks[other].Quiet() )
        {
            mActive = other;
            mMeters = max( sound.mMeters, 0.1f );
            mTanks[mActive].Begin( sound );
        }
        else
            mTanks[mActive].Last( sound );
    }
    const f32 step = 1.0f / ( cOver * mRate );
    for ( u32 at = 0; at < 2; ++at )
    {
        const f32 wanted = at == mActive and answers ? sound.mLevel : 0.0f;
        f32 loudest = 0;
        for ( size_t frame = 0; frame + 1 < in.size(); frame += 2 )
        {
            mHears[at] = wanted > mHears[at] ? min( mHears[at] + step, wanted ) : max( mHears[at] - step, wanted );
            mFed[frame] = in[frame] * mHears[at];
            mFed[frame + 1] = in[frame + 1] * mHears[at];
            loudest = max( loudest, max( abs( mFed[frame] ), abs( mFed[frame + 1] ) ) );
        }
        if ( loudest > 0.0f or not mTanks[at].Quiet() )
            mTanks[at].Add( span<const f32>( mFed ).first( in.size() ), out );
    }
}
}
