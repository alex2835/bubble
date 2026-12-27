#include "audio_nodes.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
namespace
{
// Frames between two looks at where the cutoffs go.
constexpr u32 cPiece = 64;
// Seconds in which a gain or a cutoff is most of the way there.
constexpr f32 cSmooth = 0.015f;
constexpr f32 cDeafSmooth = 0.03f;
// The ringing: two tones close enough to beat.
constexpr f32 cRing = 3730.0f;

f32 Toward( f32 seconds, f32 rate )
{
    return 1.0f - exp( -1.0f / ( seconds * rate ) );
}

void VoiceProcess( ma_node* node, const float** in, ma_uint32* countIn, float** out, ma_uint32* countOut )
{
    const u32 frames = min( *countIn, *countOut );
    *countIn = frames;
    *countOut = frames;
    VoiceNode& voice = *static_cast<VoiceNode*>( node );
    const u32 channels = voice.mChannels;
    const f32 gain = voice.mWantedGain.load( memory_order_relaxed );
    const f32 echo = voice.mWantedEcho.load( memory_order_relaxed );
    const f32 cutoff = voice.mWantedCutoff.load( memory_order_relaxed );
    if ( not voice.mBegun )
    {
        // A shot is loudest in its first millisecond: not faded in.
        voice.mGain = gain;
        voice.mEcho = echo;
        voice.mCutoff = cutoff;
        voice.mBegun = true;
    }
    ranges::copy_n( in[0], static_cast<ptrdiff_t>( frames ) * channels, out[0] );
    const f32 step = Toward( cSmooth, voice.mRate );
    const f32 pieceStep = Toward( cSmooth, voice.mRate / static_cast<f32>( cPiece ) );
    for ( u32 at = 0; at < frames; at += cPiece )
    {
        const u32 count = min( cPiece, frames - at );
        f32* dry = out[0] + static_cast<size_t>( at ) * channels;
        f32* wet = out[1] + static_cast<size_t>( at ) * channels;
        // By octaves, as it is heard.
        voice.mCutoff *= pow( cutoff / voice.mCutoff, pieceStep );
        voice.mLowPass.Set( voice.mCutoff, voice.mRate );
        voice.mLowPass.Run( dry, count, channels );
        for ( u32 frame = 0; frame < count; ++frame )
        {
            voice.mGain += ( gain - voice.mGain ) * step;
            voice.mEcho += ( echo - voice.mEcho ) * step;
            for ( u32 channel = 0; channel < channels; ++channel )
            {
                const f32 sample = dry[frame * channels + channel];
                wet[frame * channels + channel] = sample * voice.mEcho;
                dry[frame * channels + channel] = sample * voice.mGain;
            }
        }
    }
}

void EchoProcess( ma_node* node, const float** in, ma_uint32* countIn, float** out, ma_uint32* countOut )
{
    const u32 frames = min( *countIn, *countOut );
    *countIn = frames;
    *countOut = frames;
    EchoNode& room = *static_cast<EchoNode*>( node );
    const u32 channels = room.mChannels;
    const EchoSound sound{ .mSeconds = room.mSeconds.load( memory_order_relaxed ),
                           .mBright = room.mBright.load( memory_order_relaxed ),
                           .mMeters = room.mMeters.load( memory_order_relaxed ),
                           .mLevel = room.mLevel.load( memory_order_relaxed ) };
    if ( const u32 forgets = room.mForgets.load( memory_order_relaxed ); forgets != room.mForgot )
    {
        room.mForgot = forgets;
        room.mEcho->Forget();
    }
    ranges::fill_n( out[0], static_cast<ptrdiff_t>( frames ) * channels, 0.0f );
    for ( u32 at = 0; at < frames; )
    {
        const u32 count = min( static_cast<u32>( room.mIn.size() / 2 ), frames - at );
        const f32* from = in[0] + static_cast<size_t>( at ) * channels;
        f32* to = out[0] + static_cast<size_t>( at ) * channels;
        for ( u32 frame = 0; frame < count; ++frame )
        {
            room.mIn[frame * 2] = from[frame * channels];
            room.mIn[frame * 2 + 1] = from[frame * channels + ( channels > 1 ? 1 : 0 )];
        }
        const size_t samples = static_cast<size_t>( count ) * 2;
        room.mEcho->Answer( sound, span<const f32>( room.mIn ).first( samples ),
                            span<f32>( room.mOut ).first( samples ) );
        for ( u32 frame = 0; frame < count; ++frame )
        {
            to[frame * channels] = room.mOut[frame * 2];
            if ( channels > 1 )
                to[frame * channels + 1] = room.mOut[frame * 2 + 1];
        }
        at += count;
    }
}

void DeafProcess( ma_node* node, const float** in, ma_uint32* countIn, float** out, ma_uint32* countOut )
{
    const u32 frames = min( *countIn, *countOut );
    *countIn = frames;
    *countOut = frames;
    DeafNode& ears = *static_cast<DeafNode*>( node );
    const u32 channels = ears.mChannels;
    const f32 wanted = ears.mWanted.load( memory_order_relaxed );
    const f32 rings = ears.mRings.load( memory_order_relaxed );
    ranges::copy_n( in[0], static_cast<ptrdiff_t>( frames ) * channels, out[0] );
    if ( wanted <= 0.0f and rings <= 0.0f and ears.mDeaf < 1e-3f and ears.mRinging < 1e-5f )
    {
        ears.mDeaf = 0;
        ears.mRinging = 0;
        ears.mLowPass.Set( LowPass::cOpen, ears.mRate );
        return;
    }
    const f32 step = Toward( cDeafSmooth, ears.mRate );
    const f32 turn = 2.0f * glm::pi<f32>() / ears.mRate;
    for ( u32 at = 0; at < frames; at += cPiece )
    {
        const u32 count = min( cPiece, frames - at );
        f32* piece = out[0] + static_cast<size_t>( at ) * channels;
        ears.mLowPass.Set( LowPass::cOpen * pow( 420.0f / LowPass::cOpen, ears.mDeaf ), ears.mRate );
        ears.mLowPass.Run( piece, count, channels );
        for ( u32 frame = 0; frame < count; ++frame )
        {
            ears.mDeaf += ( wanted - ears.mDeaf ) * step;
            ears.mRinging += ( rings - ears.mRinging ) * step;
            ears.mTurn += turn;
            // Both tones come back to nothing together each second.
            if ( ears.mTurn > 2.0f * glm::pi<f32>() )
                ears.mTurn -= 2.0f * glm::pi<f32>();
            const f32 ring =
                ears.mRinging * ( sin( ears.mTurn * cRing ) * 0.7f + sin( ears.mTurn * ( cRing + 3.0f ) ) * 0.3f );
            const f32 gain = 1.0f - 0.7f * ears.mDeaf;
            for ( u32 channel = 0; channel < channels; ++channel )
            {
                f32& sample = piece[frame * channels + channel];
                sample = sample * gain + ( channel < 2 ? ring : 0.0f );
            }
        }
    }
}

const ma_node_vtable cVoiceTable{ .onProcess = &VoiceProcess,
                                  .onGetRequiredInputFrameCount = nullptr,
                                  .inputBusCount = 1,
                                  .outputBusCount = 2,
                                  .flags = 0 };
// Both go on with nothing coming in: a room answers after the shot.
const ma_node_vtable cEchoTable{ .onProcess = &EchoProcess,
                                 .onGetRequiredInputFrameCount = nullptr,
                                 .inputBusCount = 1,
                                 .outputBusCount = 1,
                                 .flags = MA_NODE_FLAG_CONTINUOUS_PROCESSING };
const ma_node_vtable cDeafTable{ .onProcess = &DeafProcess,
                                 .onGetRequiredInputFrameCount = nullptr,
                                 .inputBusCount = 1,
                                 .outputBusCount = 1,
                                 .flags = MA_NODE_FLAG_CONTINUOUS_PROCESSING };

bool TryInitNode( ma_node_graph& graph, const ma_node_vtable& table, u32 channels, ma_node_base& base )
{
    const ma_uint32 each[2] = { channels, channels };
    ma_node_config config = ma_node_config_init();
    config.vtable = &table;
    config.pInputChannels = each;
    config.pOutputChannels = each;
    return ma_node_init( &graph, &config, nullptr, &base ) == MA_SUCCESS;
}
}

void LowPass::Set( f32 cutoff, f32 rate )
{
    mOpen = cutoff >= cOpen or cutoff >= rate * 0.45f;
    if ( mOpen )
        return;
    // Two poles with no peak, made so that the cutoff can move under a sound.
    constexpr f32 cDamping = 1.41421356f;
    mG = tan( glm::pi<f32>() * cutoff / rate );
    mDivided = 1.0f / ( 1.0f + cDamping * mG + mG * mG );
}

void LowPass::Run( f32* frames, u32 count, u32 channels )
{
    constexpr f32 cDamping = 1.41421356f;
    const u32 filtered = min( channels, cChannels );
    if ( mOpen )
    {
        // Where it would stand had it let this by: no click when it closes.
        if ( count > 0 )
            for ( u32 channel = 0; channel < filtered; ++channel )
            {
                mFirst[channel] = 0;
                mSecond[channel] = frames[( count - 1 ) * channels + channel];
            }
        return;
    }
    for ( u32 channel = 0; channel < filtered; ++channel )
        for ( u32 frame = 0; frame < count; ++frame )
        {
            f32& sample = frames[frame * channels + channel];
            const f32 high = ( sample - ( cDamping + mG ) * mFirst[channel] - mSecond[channel] ) * mDivided;
            const f32 band = mG * high + mFirst[channel];
            mFirst[channel] = mG * high + band;
            const f32 low = mG * band + mSecond[channel];
            mSecond[channel] = mG * band + low;
            sample = low;
        }
}

bool VoiceNode::TryInit( ma_node_graph& graph, u32 channels, f32 rate )
{
    mChannels = channels;
    mRate = rate;
    return TryInitNode( graph, cVoiceTable, channels, mBase );
}

void VoiceNode::Set( f32 gain, f32 echo, f32 cutoff )
{
    mWantedGain.store( gain, memory_order_relaxed );
    mWantedEcho.store( echo, memory_order_relaxed );
    mWantedCutoff.store( clamp( cutoff, 40.0f, LowPass::cOpen ), memory_order_relaxed );
}

bool EchoNode::TryInit( ma_node_graph& graph, u32 channels, u32 rate )
{
    mChannels = channels;
    mEcho = CreateScope<Echo>( rate );
    mIn.resize( 2048 );
    mOut.resize( 2048 );
    return TryInitNode( graph, cEchoTable, channels, mBase );
}

void EchoNode::Set( const EchoSound& sound )
{
    mSeconds.store( sound.mSeconds, memory_order_relaxed );
    mBright.store( sound.mBright, memory_order_relaxed );
    mMeters.store( sound.mMeters, memory_order_relaxed );
    mLevel.store( sound.mLevel, memory_order_relaxed );
}

bool DeafNode::TryInit( ma_node_graph& graph, u32 channels, f32 rate )
{
    mChannels = channels;
    mRate = rate;
    return TryInitNode( graph, cDeafTable, channels, mBase );
}
}
