/* rr108.h -- every fixed rbp address XDJ-RR Mods uses, in one place.
 *
 * Pioneer XDJ-RR firmware 1.08, rbp SHA1 5501b312... (not PIE: these addresses are fixed).
 * Feature code takes addresses only from here. Each patch site still checks its stock value
 * (vtable slot or first instruction words, also listed here) before anything is changed.
 * Object layouts (field offsets, strides) stay with the code that reads them.
 *
 * A new firmware means a new header next to this one; the rest of the code should not change.
 *
 * Part of XDJ-RR Mods. Copyright (C) 2026 Johan Li and contributors. GPL-3.0-or-later.
 */
#ifndef RR108_H
#define RR108_H

/* ---- core: engine, message thread, UI objects (rrm_core.c) ---- */
#define A_DJ_GETINSTANCE   0x00029ed8u           /* djengine::DjEngineIF::getInstance */
#define A_MM_INSTANCE      0x018764ccu           /* juce::MessageManager::instance    */
#define A_MM_CALLONMSG     0x0034a930u           /* callFunctionOnMessageThread       */
#define A_MM_ISMSGTHREAD   0x00343414u
#define A_UIOBJMGR_HOLDER  0x01872d70u           /* [+0x110] = UiObjectManager*       */

/* ---- core: ui::Mixer vtable slots (key events, LEDs) ---- */
#define MX_SLOT_AEC        0x0046d3dcu           /* vtable for ui::Mixer: asEventCode */
#define MX_ORIG_AEC        0x002475d0u
#define MX_SLOT_LED        0x0046d3d4u           /* vtable for ui::Mixer: checkLedStat */
#define MX_ORIG_LED        0x00248264u

/* ---- core: central key stream, ui::KeyManager vtable slot (uif::IKeyManager::onKey) ---- */
#define KM_SLOT_ONKEY      0x004771d4u
#define KM_ORIG_ONKEY      0x002ef118u
/* the player's power manager, a listener behind that key stream: it restarts the
 * auto-standby and screen-saver timers on every key it sees; keys a mod keeps are passed to it */
#define A_PM_GET           0x0028d2e8u           /* ui::IUiObjManager::getPowerManager() */
#define PMG_W0             0xe3023d70u           /* movw r3, #0x2d70  (A_UIOBJMGR_HOLDER) */
#define PMG_W1             0xe3403187u           /* movt r3, #0x187 */
#define A_PM_ONKEY         0x0024318cu           /* uif::IPowerManager::onKey(IKeyInput const&) */
#define PMK_W0             0xe92d4038u           /* push {r3, r4, r5, lr} */
#define PMK_W1             0xe1a04000u           /* mov r4, r0 */

/* ---- core: Beat FX execute slots and the manager's mix (rrm_bfx.c) ----
 * VT_* = vtable address; the execute slot is VT_* + 16. FN_*_EXEC = stock execute. */
#define VT_BE_PITCH        0x003c3e98u
#define FN_BE_PITCH_EXEC   0x0006d2d0u
#define VT_BE_REVERB       0x003c3fe8u
#define FN_BE_REVERB_EXEC  0x0006ec84u
#define VT_BE_ROLL         0x003c5110u
#define FN_BE_ROLL_EXEC    0x00070360u
#define VT_BE_SPIRAL       0x003c51f0u
#define FN_BE_SPIRAL_EXEC  0x000712c8u
#define VT_BE_TRANS        0x003c53b8u
#define FN_BE_TRANS_EXEC   0x0007197cu
#define VT_BE_DELAY        0x003ca830u
#define FN_BE_DELAY_EXEC   0x00098474u
#define VT_BE_ECHO         0x003ca8f8u
#define FN_BE_ECHO_EXEC    0x00098f80u
#define VT_BE_FLANGER      0x003ca9a0u
#define FN_BE_FLANGER_EXEC 0x00099c00u
#define OP_ADDR            0x0006b59cu           /* BeatEffectManager::operateBeatEffect(Float2*, int, bool) */
#define OP_W0              0xe92d45f8u           /* push {r3, r4, r5, r6, r7, r8, sl, lr} */
#define OP_W1              0xe1a06001u           /* mov r6, r1 */

/* ---- rrfx: Beat FX selection (DjEngineIF, ui::MasterInnards, ui::Mixer) ---- */
#define A_DJ_SETTYPE       0x0004a740u
#define A_DJ_GETTYPE       0x0004a7f0u
#define A_DJ_SWITCHMAXMIN  0x0004b2a0u
#define A_DJ_QVALID        0x0004b4d4u
#define A_DJ_SETQ          0x0004b350u
#define A_DJ_SETLEVEL      0x0004ac98u
#define A_DJ_GETPCT        0x0004b0a8u           /* DjEngineIF::getBeatEffectPercent() const */
#define A_DJ_SETPCT        0x0004aff8u           /* DjEngineIF::setBeatEffectPercent(long)   */
#define MSI_VPTR           0x004777f8u           /* vtable for ui::MasterInnards (+8)        */
#define MSI_SLOT_TYPE      (MSI_VPTR + 13 * 4)
#define MSI_SLOT_ENABLE    (MSI_VPTR + 14 * 4)
#define MSI_SLOT_BEAT      (MSI_VPTR + 16 * 4)
#define MSI_ORIG_TYPE      0x002bfa34u
#define MSI_ORIG_ENABLE    0x002bedfcu
#define MSI_ORIG_BEAT      0x002c0c10u
#define MX_SLOT_UPDMASTER  0x0046d3ccu           /* ui::Mixer::updateMasterStatus(bool) */
#define MX_ORIG_UPDMASTER  0x00247a50u
#define MX_SLOT_GETMASTER  0x0046d3f4u           /* ui::Mixer::getMasterStat()         */
#define MX_ORIG_GETMASTER  0x00247a1cu
#define MX_SLOT_GETMTHUNK  0x0046d438u           /* non-virtual thunk (this-116)       */
#define MX_ORIG_GETMTHUNK  0x00247a14u

/* ---- d28: free Beat FX TIME (module fxtime; CODE, rbp 1.08) ----
 * The RX2's MasterInnards::onEv_BeatFxTime (RX2 0x2eda04) has no RR copy; every engine call it
 * makes exists on the RR. Its order: getBeatEffectTime / Max / Min (or the % trio for Reverb and
 * Pitch, UI code 3 / 6 at MasterInnards+60), clamp, setBeatEffectTime(ms) (returns 0 = done),
 * btn = MasterInnards::checkBeatGrayOut(this, ms, step) (the RR has it, never called: it also sets
 * the "between buttons" byte +70 that getStat shows), setBeatEffectBeatButton(btn, false) when the
 * button differs (false: BeatEffect::checkBeatButtonRange keeps the time, only the button index
 * moves), setBeatEffectQuantizeOnOff(false), MasterInnards+220 = 12 (getStat re-applies the
 * button stored there when it is 0..11: 12 turns that off; RX2 +0xe0). The RX2's own free-time
 * byte (+0x4b) has no RR counterpart. Guard: words 2-3 of each. */
#define A_DJ_SETBFXTIME    0x0004a898u           /* setBeatEffectTime(unsigned long) -> int  */
#define A_DJ_GETBFXTIME    0x0004a948u           /* getBeatEffectTime()                      */
#define A_DJ_GETBFXMAXT    0x0004aa98u           /* getBeatEffectMaxTime() const             */
#define A_DJ_GETBFXMINT    0x0004ab40u           /* getBeatEffectMinTime() const             */
#define A_DJ_SETBFXBTN     0x0004ad48u           /* setBeatEffectBeatButton(EnBeatButtonType, bool) */
#define A_DJ_GETBFXBTN     0x0004ae00u           /* getBeatEffectBeatButton() const          */
#define A_DJ_GETBFXMAXP    0x0004b150u           /* getBeatEffectMaxPercent() const          */
#define A_DJ_GETBFXMINP    0x0004b1f8u           /* getBeatEffectMinPercent() const          */
#define A_DJ_ISBFXQ        0x0004b400u           /* isBeatEffectQuantizeOn() const           */
/* A_DJ_GETPCT, A_DJ_SETPCT, A_DJ_SETQ: see rrfx above */
#define BFX_GET_W2         0xe5940000u           /* the getters: ldr r0, [r4] */
#define BFX_GET_W3         0xe3500000u           /*              cmp r0, #0   */
#define BFX_SET_W2         0xe59f4090u           /* setBeatEffectTime / Percent / QuantizeOnOff: ldr r4, [pc, #144] */
#define BFX_SET_W3         0xe5940000u           /*                                              ldr r0, [r4]       */
#define BFX_SETBTN_W2      0xe59f6098u           /* setBeatEffectBeatButton: ldr r6, [pc, #152] */
#define BFX_SETBTN_W3      0xe1a04002u           /*                          mov r4, r2         */
#define MI_GRAYOUT2        0x002c255cu           /* ui::MasterInnards::checkBeatGrayOut(long, long) -> EnBeatButtonType */
#define MI_GRAYOUT2_W2     0xe59f849cu           /*   ldr r8, [pc, #1180] */
#define MI_GRAYOUT2_W3     0xe24dd00cu           /*   sub sp, sp, #12     */
#define MI_CODE            60u                   /* int: UI type code (3 Reverb, 6 Pitch: % types) */
#define MI_BTN_HOLD        220u                  /* int: button getStat re-applies when 0..11 */
#define MI_BTN_FREE        12

/* ---- param (d23): the AUX knob and AUX gain switch as the Color FX PARAMETER knob ----
 * onEv_AuxLevel(float v 0..1): stock only calls setDigitalTrim(aux ch 3, v); Trim::setValue
 * indexes a 256-entry curve with (int)(0.5 + v * 255), no clamp, so v is 0..1.
 * onEv_AuxGainSW(SW): stock stores SW at MasterInnards +232 and maps it (table 0x477898:
 * 0->0 1->1 2->2, else 1) to setAuxATT. AuxChannel::getGain by ATT: 0 -> 0.0 (muted),
 * 1 -> 0.977, 2 -> 1.979 (+6 dB). So ATT 0 = the switch's OFF (static analysis, d23). */
#define MSI_SLOT_AUXSW     (MSI_VPTR + 21 * 4)   /* ui::MasterInnards::onEv_AuxGainSW(SW_AUX_GAIN) */
#define MSI_ORIG_AUXSW     0x002be414u
#define MSI_SLOT_AUXLVL    (MSI_VPTR + 22 * 4)   /* ui::MasterInnards::onEv_AuxLevel(float)        */
#define MSI_ORIG_AUXLVL    0x002bdf7cu
#define MSI_AUXSW_OFF      232u                  /* MasterInnards: last SW_AUX_GAIN value         */
#define A_DJ_GETAUXATT     0x0004c680u           /* DjEngineIF::getAuxATT() const -> EnAuxATT     */
#define A_DJ_GETDTRIM      0x00049960u           /* DjEngineIF::getDigitalTrim(ch) const -> float (r0) */
#define DJ_CH_AUX          3                     /* EnMixerChannel of AUX (stock onEv_AuxLevel)  */
/* Stock PARAMETER input, never called on the RR: DjEngineIF::setSoundColorFxParameter(ch, v)
 * -> InputChannel +40 (the active Color FX) -> SoundColorFx::adjustParameter(6, v): v clamped
 * to 0..1, stored at +20, then changeColorParameter(). Every stock constructor sets +20 = 0.5.
 * Read by Filter::calcParameter (damping 2..0.06 = resonance) and Dubecho::calcFeedback
 * (feedback +128/+140); Noise and Pitch: empty changeColorParameter, +20 unused.
 * switchNextSoundColorFx copies +20 to the next effect. Decks = EnMixerChannel 0 / 1, as
 * MixerChInnards::onEv_ColorFxVolume passes them to setSoundColorFxColor (UI thread). */
#define A_DJ_SETCFXPARAM   0x0004b7b0u           /* DjEngineIF::setSoundColorFxParameter(ch, float) */
#define CFX_PARAM_STOCK    0.5f                  /* stock +20 from every constructor */

/* ---- colorfx: mixer channels and SoundColorFx ---- */
#define A_ME_SINGLETON     0x010d6500u           /* mixerengine::MixerEngine::_singletonInstance */
#define MIXCH_VPTR         0x003c9410u           /* vtable for mixerengine::MixerChannel (+8)    */
#define MICCH_VPTR         0x003c9348u           /* MicChannel. riser reads its TRIM at +192 as the
                                                  * MIC LEVEL (the ADC value); *unconfirmed* that
                                                  * +192 is the physical LEVEL pot -- see src/mods/riser */
#define AUXCH_VPTR         0x003c5978u           /* AuxChannel                                   */
#define USBCH_VPTR         0x003c9500u           /* UsbChannel                                   */
#define CFX_VPTR_OFF       0x003d2ff8u           /* stock SoundColorFx vtables + 8, slot order:  */
#define CFX_VPTR_FILTER    0x003d2ad8u           /*   off, filter, noise, dubecho, pitch          */
#define CFX_VPTR_NOISE     0x003d2b78u
#define CFX_VPTR_DUBECHO   0x003d29c8u
#define CFX_VPTR_PITCH     0x003d3060u
#define A_SCFX_ADJUST      0x0009e208u           /* SoundColorFx::adjustParameter (stores +16/+20) */
#define A_AE_GETSR         0x0006bf18u           /* AbstractEffector::getSamplingRate              */
#define A_AE_GETNS         0x0006bf20u           /* AbstractEffector::getNumSamples                */
#define A_AE_GETINVSR      0x0006bf28u           /* AbstractEffector::getInverseSamplingRate       */
#define A_TI_SCFX          0x003d2990u           /* typeinfo for mixerengine::SoundColorFx         */

/* d24 Noise+: stock SoundColorFxNoise::execute (0x9f68c) reads the channel TRIM as
 * float *(obj+28) (MixerChannel+192, set at construction), index = (unsigned)((0.5 + v*1023)
 * * 0.25), gain = DigitalTrimCurve[index] (256 floats; the table at 0x3d2ba8 is the one it uses,
 * literal 0x3d2b70 + 56). Guards: [127] = 0.36351085, [255] = 1.0. */
#define CFX_NOISE_TRIMPTR  28                    /* stock Noise object: float* to the TRIM value  */
#define IC_TRIM            192                   /* MixerChannel: TRIM value 0..1                  */
#define A_TRIM_CURVE       0x003d2ba8u           /* DigitalTrimCurve (Noise's copy), 256 floats    */
#define TRIM_CURVE_G127    0x3eba1e18u
#define TRIM_CURVE_G255    0x3f800000u

/* d24 fix round, Filter Echo BPM. The display cache (0x011da7e8, read by
 * UiHid_CtrlDisp_Get_Bpmx10) never held a BPM in standalone mode (d24 run), so it is gone.
 * DjEngineIF::getPlayerBpm (0x4850c) -> dsp::BpmManager::getDeckBpm (0x4e118) is not used
 * either: it writes its own cache and clears the player's "reset BPM display" flag
 * (setResetBpmDisplayStatus), which the UI may need. We call what it calls for a track with a
 * beat grid, the const PlayEngine::getQBpmForDisplay(EnPlayerChannel, bool) (0x5b51c ->
 * BpmSync::getQBpmForDisplay 0x6059c): bool false = the grid BPM (u16), bool true =
 * round(grid * (1 + Player::getTempo)) = the BPM with the tempo slider (CODE). Returns
 * 0xffffffff when no grid. Unit: x100 by the Pioneer grid format, *unconfirmed* (the code
 * accepts x100 or x10 by range and logs which). Player channel 0 / 1 = MixerChannel id 0 / 1,
 * *unconfirmed* (logged as CFX_BPM). Guard: words 2-3 (the bench stub covers words 0-1). */
#define FN_PE_QBPM         0x0005b51cu           /* PlayEngine::getQBpmForDisplay(ch, bool) const */
#define FN_PE_QBPM_W2      0xe3500000u           /* cmp r0, #0       */
#define FN_PE_QBPM_W3      0xe24dd014u           /* sub sp, sp, #20  */
#define PE_BPM_NONE        0xffffffffu

/* ---- d24 step 6: slip reverse probe (CODE, rbp 1.08; on the unit *unconfirmed*) ----
 * DjEngineIF deck calls the RR panel never makes (no REV / SLIP key code on the RR). Each one
 * gets PlayEngine from its own cell and goes on to PlayEngine / Player; `this` is the
 * DjEngineIF instance. Guard: words 2-3 of each (the bench stub covers words 0-1). */
#define A_DJ_SETSLIPMODE   0x000485ccu           /* setSlipMode(EnPlayerChannel, bool)      */
#define A_DJ_ISSLIPMODEON  0x00048684u           /* isSlipModeOn(EnPlayerChannel) const     */
#define A_DJ_ISSLIPPING    0x00048734u           /* isSlipping(EnPlayerChannel) const       */
#define A_DJ_SETREVERSE    0x00044460u           /* setReverse(EnPlayerChannel, bool)       */
#define A_DJ_GETREVERSE    0x00044518u           /* getReverse(EnPlayerChannel) const       */
#define A_DJ_SETVSAVALUE   0x000455e8u           /* setVinylSpeedAdjustValue(EnPlayerChannel, int), d26; words as setSlipMode */
#define A_DJ_GETVSAVALUE   0x000456a0u           /* getVinylSpeedAdjustValue(EnPlayerChannel) const, d26; words as the getters */
#define DJ_SET_W2          0xe59f6098u           /* setSlipMode, setReverse: ldr r6, [pc, #152] */
#define DJ_SET_W3          0xe1a04002u           /*                          mov r4, r2         */
#define DJ_GET_W2          0xe59f4090u           /* the three getters: ldr r4, [pc, #144]   */
#define DJ_GET_W3          0xe5940000u           /*                    ldr r0, [r4]         */
/* d28: needle search on SHIFT + jog turn (CODE, rbp 1.08). The RR has the
 * engine (and the RX2's touch-strip classes, no touch screen); the RX2's onKey_NeedleSearch: if loaded,
 * not scratching, not in cue standby, not jog sampling, not slipping, not scanning:
 * startNeedleSearch(ch, fraction 0..1) and, without its touch hold, stopNeedleSearch at once (a jump).
 * NeedleSearch::searchMeasure snaps the target to the nearest beat / bar start when the track has a
 * beat grid (CODE). Times in ms (PlayEngine); total TOTAL_TIME_UNKNOWN = 0x7fffffff. Guard words 2-3:
 * the getters and stop as DJ_GET_W2 / W3, start as DJ_SET_W2 / W3. Jog keys (onKey_Jog 0x277ec0): op 4,
 * key+20 = the jog's RUNNING pulse counter, not a step (JogPulse::update 0xa2a2c takes new - last and
 * ignores a jump above a limit; HW d28 package 1: read as a step it gave millions of bars), speed
 * (float) at key+16; JogTouch op 0 = touch, else release.
 * d28 fix round: needle search taken out again; these addresses stay for a
 * rework. Nothing uses them now. */
#define A_DJ_NS_START      0x000479c4u           /* startNeedleSearch(EnPlayerChannel, float) */
#define A_DJ_NS_STOP       0x00047a7cu           /* stopNeedleSearch(EnPlayerChannel)         */
#define A_DJ_NS_ON         0x00047b2cu           /* isNeedleSearching(EnPlayerChannel) const  */
#define A_DJ_ISLOADED      0x000431d8u           /* isLoaded(EnPlayerChannel) const           */
#define A_DJ_TOTALTIME     0x000434a0u           /* getTotalTime(EnPlayerChannel) const, ms   */
#define A_DJ_ISPLAYING     0x000439e0u           /* isPlaying(EnPlayerChannel) const          */
#define A_DJ_PLAYTIME      0x00043b48u           /* getPlayingTime(EnPlayerChannel) const, ms */
#define A_DJ_ISSCRATCHING  0x00045050u           /* isJogScratching(EnPlayerChannel) const    */
#define A_DJ_ISCUESTANDBY  0x00045c40u           /* isInCueStandby(EnPlayerChannel) const     */
#define A_DJ_ISJOGSAMPLING 0x00045da0u           /* isJogSampling(EnPlayerChannel) const      */
#define A_DJ_ISSCANNING    0x000447e8u           /* isScanning(EnPlayerChannel) const         */
#define DJ_TOTAL_UNKNOWN   0x7fffffff
/* d27: vinyl brake mode and the brake time table (CODE).
 * setVinylSpeedAdjustMode(ch, touch, release): T&R = (1, 1), TOUCH = (1, 0), RELEASE = (0, 1);
 * the two getters answer the current flags (bool). INV_TIME_TBL_: 256 floats in .rodata,
 * 1 / entry = ms for a full stop or start (0 for values 0-11 = instant). */
#define A_DJ_SETVSAMODE    0x000453c8u           /* setVinylSpeedAdjustMode(EnPlayerChannel, bool, bool) */
#define DJ_SETVSAMODE_W2   0xe59f70a0u           /*   ldr r7, [pc, #160] */
#define DJ_SETVSAMODE_W3   0xe1a04002u           /*   mov r4, r2         */
#define A_DJ_GETVSATOUCH   0x00045488u           /* getVinylSpeedAdjustModeTouch(ch) const; words as the getters */
#define A_DJ_GETVSARELEASE 0x00045538u           /* getVinylSpeedAdjustModeRelease(ch) const; words as the getters */
#define VSA_INV_TIME_TBL   0x003ca090u           /* playengine::VinylSpeedAdjust::INV_TIME_TBL_ */
#define VSA_INV_128        0x3b46980cu           /* entry 128 (330 ms), identity check */
#define VSA_INV_255        0x393d460eu           /* entry 255 (5.54 s), identity check */
/* ui::PlayerInnards::onKey_Vinyl(IKeyInput const&): press (op low nibble 0) toggles vinyl mode
 * of player (this+0x26 == 2) and saves the player setting; no SHIFT check (CODE). Inline hook,
 * log only. */
#define PI_ONKEY_VINYL     0x002781ecu
#define PI_VINYL_W0        0xe92d4038u           /* push {r3, r4, r5, lr} */
#define PI_VINYL_W1        0xe1a04000u           /* mov r4, r0            */
#define PI_DECK_BYTE       0x26                  /* PlayerInnards: 2 = player 1 (deck 2)   */

/* d30 stems controls (d30 step 6, CODE). ui::Player (two objects, channel 1 / 2 at
 * +0x26, made by UiObjectManager::init 0x28a4a4 / 0x28a4dc). PlayerSkeleton::onLedStatAsked 0x243828
 * calls vtable +0x58 = ui::Player::checkLedStat(LedStat&). Player + 0x138 = PlayerInnards*
 * (Player::getInnards 0x269034). PlayerInnards (160 bytes, vtable address point 0x471248, channel at
 * +0x26): pad mode +0x74 (0/1 hot cue, 2 beat loop, 3 slip loop, 4 beat jump), beat loop page byte
 * +0x79 (BEAT LOOP in mode 2: page ^= 1, list not checked; else mode = 2 only if the held-pad list at
 * +0x7c is empty, i.e. its head points at itself; onPhysicalKey 0x27ab30 / 0x27ad00). */
#define UIP_SLOT_LED       0x00470f00u           /* vtable for ui::Player: checkLedStat */
#define UIP_ORIG_LED       0x0026e618u
#define UIP_VTBL           0x00470ea8u           /* ui::Player address point (identity check) */
#define UIP_CH             0x26                  /* u8 channel 1 / 2 */
#define UIP_INNARDS        0x138
#define PI_VTBL            0x00471248u           /* ui::PlayerInnards address point (identity check) */
#define PI_PADMODE         0x74                  /* int32 */
#define PI_PAGE_BEATLOOP   0x79                  /* u8 */
#define PI_PADLIST         0x7c                  /* list head: empty when it points at itself */
/* d35: beat jump bank 3 (CODE). Pad mode 4 = beat jump; its page byte +0x7b (0 = +-1 / +-2,
 * 1 = +-4 / +-8; BEAT JUMP flips it, PlayerInnards::onPhysicalKey 0x27acec). onKey_Pad 0x279a04 calls
 * DjEngineIF::playBeatJump(dj = innards +0x30, engine channel = deck byte == 2, signed beats); the
 * engine (Player::playBeatJump 0x8158c) takes any count inside getJumpableNumOfBeats and keeps it at
 * Player +0xf30 for the indicator, which only draws 1 / 2 / 4 / 8. The two ui::Players are the
 * first two entries of UiObjectManager +0x3c (count +0x44; UiObjectManager::init 0x28a4a4 / 0x28a50c). */
#define PI_PAGE_BEATJUMP   0x7b                  /* u8 */
#define PI_DJ              0x30                  /* DjEngineIF * (the one getInstance returns) */
#define UIM_PLAYERS        0x3c                  /* UiObject ** */
#define UIM_NPLAYERS       0x44                  /* int */
#define A_DJ_BEATJUMP      0x000476fcu           /* DjEngineIF::playBeatJump(ch, beats) */
#define DJBJ_W0            0xe92d41f0u           /* push {r4, r5, r6, r7, r8, lr} */
#define DJBJ_W1            0xe1a05001u           /* mov r5, r1 */
/* d37: page 4 direct jump (CODE). Player::playBeatJump 0x8158c refuses any count past
 * getJumpableNumOfBeats (what the deck's PcmReader holds decoded), so page 4 moves the position itself,
 * as the factory console's `jump` does (DjEngineIF::setPlayingTime 0x43a90 -> PlayEngine::setPlayingTime
 * 0x59a04 -> Player::setPlayingPosition(pos, false)), but in samples, not ms. PlayEngine singleton cell
 * 0x10d68b0 (getInstance / setPlayingTime literal); its Players: vector at +12 / +16, indexed by engine
 * channel. playengine::Player vtable address point 0x3c9a70 (Player::Player 0x8a730). The beat grid:
 * Player::getBeatPosInfo 0x7e928 -> common::BeatPosition: +0 non-zero = a grid, +4 grid offset (ms),
 * vector<myBeat> at +16 / +20, 8 bytes each: +2 u16 bpm x 100, +4 u32 ms (Player::getQuantizedBpm
 * 0x7ea6c searches it the same way; Loop::calcBeatJumpPoint 0xa4a48 steps along it, ms x 44.1). */
#define PE_CELL            0x010d68b0u           /* playengine::PlayEngine * (0 before the first use) */
#define PE_PLAYERS         12                    /* std::vector<Player *> begin / end at +12 / +16 */
#define PLE_VTBL           0x003c9a70u           /* playengine::Player address point */
#define A_PE_GETPOS        0x00059a78u           /* PlayEngine::getPlayingPosition(ch) -> samples */
#define PE_GET_W0          0xe590300cu           /* every PlayEngine getter used: ldr r3, [r0, #12] */
#define PE_GET_W1          0xe5902010u           /* ldr r2, [r0, #16] */
#define A_PE_ISLOOP        0x0005a9f8u           /* PlayEngine::isLooping(ch) */
#define A_PE_ISPLAY        0x000599d8u           /* PlayEngine::isPlaying(ch) */
#define A_PE_ISSLIPON      0x0005b9f4u           /* PlayEngine::isSlipModeOn(ch) */
#define A_PL_SETPOS        0x0007c540u           /* Player::setPlayingPosition(long, bool) */
#define PL_SETPOS_W0       0xe92d40f8u           /* push {r3, r4, r5, r6, r7, lr} */
#define PL_SETPOS_W1       0xe1a04000u           /* mov r4, r0 */
#define A_PL_BEATPOS       0x0007e928u           /* Player::getBeatPosInfo() -> BeatPosition * */
#define PL_BEATPOS_W0      0xe59000c8u           /* ldr r0, [r0, #200] */
#define PL_BEATPOS_W1      0xe3500000u           /* cmp r0, #0 */
#define A_PL_QBPM          0x0007ea6cu           /* Player::getQuantizedBpm() -> bpm x 100 */
#define PL_QBPM_W0         0xe5903e78u           /* ldr r3, [r0, #3704] */
#define PL_QBPM_W1         0xe92d4070u           /* push {r4, r5, r6, lr} */
#define A_PL_TOTLEN        0x0007c4a0u           /* Player::getTotalLength() -> samples */
#define PL_TOTLEN_W0       0xe59000c8u           /* ldr r0, [r0, #200] */
#define PL_TOTLEN_W1       0xe92d4008u           /* push {r3, lr} */
#define BP_OFFSET          4
#define BP_BEATS           16                    /* vector<myBeat> begin / end */
#define BEAT_BPM           2                     /* u16 */
#define BEAT_MS            4                     /* u32 */
/* d38: page 4 through stock Player::playBeatJump without its buffer limit (CODE). Player::playBeatJump
 * 0x8158c: getJumpableNumOfBeats 0x7f6e0, the count against it (fwd low u16, back high u16), then at
 * 0x815d0 the stock jump: selectCurrentLoop(0), the current loop object +0xedc, cancelReservation(8),
 * LoopAdjust exit, the loop's own playBeatJump (vtable +72 Loop, +76 LoopQuantize when +0xec0 -> +8 is set:
 * moves a running loop, keeps the phase, handles pause with setToBackCue / startAudiblePause), the
 * indicator count +0xf30, delayedStartScan; epilogue at 0x81680 (add sp, #20; pop {r4, r5, pc}). Our
 * thunk makes the same frame (push {r4, r5, lr}; sub sp, #20; n at sp+12, r4 = Player, r5 = n) and
 * branches to 0x815d0. The buffer limit is the only part left out: getJumpableNumOfBeats's state checks
 * (0x7f6e0-0x7f78c) are read by us first, the same fields (all words below checked at install). */
#define A_PL_BEATJUMP      0x0008158cu           /* Player::playBeatJump(int) */
#define PLBJ_W0            0xe92d4030u           /* push {r4, r5, lr} */
#define PLBJ_W1            0xe24dd014u           /* sub sp, sp, #20 */
#define A_PLBJ_BODY        0x000815d0u           /* after the jumpable check */
#define A_PLBJ_BODY_ASM    "0x000815d0"          /* the same, for the thunk's literal */
#define PLBJ_B0            0xe1a00004u           /* mov r0, r4 */
#define PLBJ_B1            0xe3a01000u           /* mov r1, #0 */
#define PLBJ_B2            0xebffef7bu           /* bl selectCurrentLoop 0x7d3cc */
#define PLBJ_B3            0xe5940edcu           /* ldr r0, [r4, #3804] */
#define A_PLBJ_EPI         0x00081680u
#define PLBJ_E0            0xe28dd014u           /* add sp, sp, #20 */
#define PLBJ_E1            0xe8bd8030u           /* pop {r4, r5, pc} */
#define A_PL_JUMPABLE      0x0007f6e0u           /* Player::getJumpableNumOfBeats() const: its state checks */
#define PLJ_W_QCELL        0xe5903ec0u           /* 0x7f6e0 ldr r3, [r0, #3776]  (+0xec0 -> u8 +8) */
#define PLJ_W_QON          0xe5d35008u           /* 0x7f6ec ldrb r5, [r3, #8] */
#define PLJ_W_QWAIT        0xe5d03f35u           /* 0x7f6fc ldrb r3, [r0, #3893]  (+0xf35) */
#define PLJ_W_F36          0xe5d43f36u           /* 0x7f730 ldrb r3, [r4, #3894] */
#define PLJ_W_E67          0xe5d43e67u           /* 0x7f73c ldrb r3, [r4, #3687] */
#define PLJ_W_F04          0xe5943f04u           /* 0x7f748 ldr r3, [r4, #3844]  (-> u8 +12) */
#define PLJ_W_F04B         0xe5d3300cu           /* 0x7f754 ldrb r3, [r3, #12] */
#define PLJ_W_RSVM         0xe3e01008u           /* 0x7f764 mvn r1, #8 */
#define PLJ_W_RSV          0xebfffec6u           /* 0x7f768 bl isReserved 0x7f288 */
#define PLJ_W_E9C          0xe5943e9cu           /* 0x7f774 ldr r3, [r4, #3740]  (-> u8 +8) */
#define PLJ_W_E9CB         0xe5d33008u           /* 0x7f778 ldrb r3, [r3, #8] */
#define PLJ_W_F27          0xe5d43f27u           /* 0x7f784 ldrb r3, [r4, #3879] */
#define A_PL_ISRESERVED    0x0007f288u           /* Player::isReserved(unsigned) const */
#define PLRSV_W0           0xe3110001u           /* tst r1, #1 */
#define PLRSV_W1           0x0a000008u           /* beq 0x7f2b4 */
#define PLJ_CHECKS { { 0x0007f6e0u, PLJ_W_QCELL }, { 0x0007f6ecu, PLJ_W_QON }, { 0x0007f6fcu, PLJ_W_QWAIT }, \
    { 0x0007f730u, PLJ_W_F36 }, { 0x0007f73cu, PLJ_W_E67 }, { 0x0007f748u, PLJ_W_F04 }, { 0x0007f754u, PLJ_W_F04B }, \
    { 0x0007f764u, PLJ_W_RSVM }, { 0x0007f768u, PLJ_W_RSV }, { 0x0007f774u, PLJ_W_E9C }, { 0x0007f778u, PLJ_W_E9CB }, \
    { 0x0007f784u, PLJ_W_F27 }, { A_PL_ISRESERVED, PLRSV_W0 }, { A_PL_ISRESERVED + 4, PLRSV_W1 }, \
    { A_PL_BEATJUMP, PLBJ_W0 }, { A_PL_BEATJUMP + 4, PLBJ_W1 }, { A_PLBJ_BODY, PLBJ_B0 }, { A_PLBJ_BODY + 4, PLBJ_B1 }, \
    { A_PLBJ_BODY + 8, PLBJ_B2 }, { A_PLBJ_BODY + 12, PLBJ_B3 }, { A_PLBJ_EPI, PLBJ_E0 }, { A_PLBJ_EPI + 4, PLBJ_E1 } }
#define PL_QCELL           0xec0                 /* -> u8 +8: set = LoopQuantize jump (CODE); 0 with QUANTIZE on (HW d38): meaning *unconfirmed* */
#define PL_QWAIT           0xf35                 /* u8: a refusal of getJumpableNumOfBeats, read only with +0xec0 -> +8 set (CODE); meaning *unconfirmed* */
#define PL_F36             0xf36
#define PL_E67             0xe67
#define PL_F04             0xf04                 /* ptr -> u8 +12 */
#define PL_E9C             0xe9c                 /* ptr -> u8 +8 */
#define PL_F27             0xf27
/* uif::LedStat as made by UiObjectManager::init 0x289f18: 59 ID rows x 2 channels (index table
 * 236 bytes, calloc), records calloc(1, 4400) = 100 records of 44 bytes. Never append past it. */
#define LEDSTAT_MAX_RECS   100u

/* ---- fxeq: Color FX execute slots (VT_* + 16) and the mic knobs ---- */
#define VT_SCFX_DUBECHO    0x003d29c0u
#define FN_SCFX_DUBECHO_EXEC 0x0009d05cu
#define VT_SCFX_FILTER     0x003d2ad0u
#define FN_SCFX_FILTER_EXEC  0x0009ea10u
#define VT_SCFX_NOISE      0x003d2b70u
#define FN_SCFX_NOISE_EXEC   0x0009f5b4u
#define VT_SCFX_PITCH      0x003d3058u
#define FN_SCFX_PITCH_EXEC   0x000a0c04u
#define MIC_SLOT_ENABLE    0x0047795cu           /* ui::MicInnards vtable slots */
#define MIC_ORIG_ENABLE    0x002c5134u
#define MIC_SLOT_TRIM      0x00477960u
#define MIC_ORIG_TRIM      0x002c504cu
#define MIC_SLOT_EQHI      0x00477964u
#define MIC_ORIG_EQHI      0x002c4e6cu
#define MIC_SLOT_EQLOW     0x00477968u
#define MIC_ORIG_EQLOW     0x002c4f5cu
#define DJIF_CELL          0x010d6420u           /* djengine::DjEngineIF::_singletonInstance */
#define DJIF_GETEQ         0x0004a1b8u           /* getEqualizer(ch, band) const -> float (r0) */
#define DJIF_GETVALID      0x0004d144u           /* getInputChValidStatus(ch) -> 0 off 1 on 2 talkover */

/* ---- observe: DirectFB display layer state ---- */
#define DS_SURFACE_INFO    0x016e13f8u           /* 55 entries x 36 bytes */
#define DS_LAYERS_INFO     0x016e1bb4u           /* 16 bytes per layer    */
#define DS_S_DFB           0x016e1c54u
#define DS_LAYER_COUNT     0x016e1c58u
#define DS_S_LAYER         0x016e1c5cu
#define DS_LAYER_IDX       0x016e1c60u
#define UI_DFB             0x01872b38u           /* ui::DirectFbIf statics */
#define UI_PRIMARY         0x01872b3cu
#define UI_SCR_W           0x01872b40u
#define UI_SCR_H           0x01872b44u

/* ---- wave: scrolling waveform ---- */
#define WV_SETUP           0x001f4dfcu           /* ui_PlayMode_Wave_SetUpData */
#define WV_W0              0xe92d4ff0u           /* push {r4-r11, lr} */
#define WV_W1              0xed2d8b02u           /* vpush {d8} */
#define WV_ST              0x0171ae70u           /* st_ui_playmode_wave_data: deck*32+4 -> data owner */
#define WV_FLAGS           0x0002ee10u           /* owner + : 16-byte entry records, flags at +12 */
#define WV_MONO            0x01e32cf8u           /* + deck*WV_MONO_STRIDE + 12: 1 = monochrome background */
#define WV_MONO_STRIDE     0x1e898u
/* d29 stems probe: PcmReader::getStreamAt. vtable for
 * common::PcmReader 0x3a7cb8, address point 0x3a7cc0, slot +16. Player +0xc8 = PcmReader*
 * (Player::Player 0x8a9f4 stores the new PcmReader there; decks.c reads its path from it). */
#define PCMR_SLOT_STREAMAT 0x003a7cd0u
/* The thread that plays: the ALSA callback thread, named "JuceALSA" (/proc/<pid>/task/<tid>/comm;
 * seen in the CPU_T lines of the d29 and d30 runs). Other threads read the decks too: right after
 * a load one reads ~35,000 calls/s from the track start (d30 run 2026-11-19: the cue buffering,
 * *unconfirmed* which code), AutoCue a few hundred. Only the playing threads may be mixed. */
#define RBP_AUDIO_THREAD   "JuceALSA"
#define RBP_MT_THREAD      "FGPR:"      /* Master Tempo worker "FGPR:N": TimeStretchFGPR::run 0x9581c -> calcurate
                                         * 0x94904 -> TimeStretch::getStreamAt 0xae6ac (4 calls), CODE */
#define PCMR_STREAMAT      0x0003c41cu
#define PLAYER_PCMREADER   0xc8u
/* d30 step 7: the player's cue buffers, inside the PcmReader (CODE: getCueStreamAt 0x39c70,
 * isCueBufferedAt 0x39dd4, HotCueBuffer::setInPoint 0x36240 / storeBuffer 0x36250). Cue type 0
 * (the CUE point): state word +168 (3 = buffered), in-point +172 (44.1 kHz frames). Hot cue types
 * 1-8 (storeBuffer refuses others): a HotCueBuffer at +PCMR_HOTCUE + (type - 1) * PCMR_HOTCUE_STRIDE,
 * +0 state (0 in-point set, 1 storing, 2 stored), +4 in-point; the buffer runs from 97,020 frames
 * before it to 97,019 after. Read only, from our worker (fault-safe peeks). */
#define PCMR_CUE_STATE     0xa8u
#define PCMR_CUE_POS       0xacu
#define PCMR_CUE_READY     3u
#define PCMR_HOTCUE        0x0042c170u
#define PCMR_HOTCUE_STRIDE 0x0017afc8u
#define PCMR_HOTCUE_STORED 2u
#define PE_CELL            0x010d68b0u           /* playengine::PlayEngine::_singletonInstance */
/* d27: 3-band bottom overview. ui_Counter_FillWaveBuff_New (CODE) locks the deck's 300 x 34
 * window s_ct_wave_windowid[stDeckNum], fills it bottom-up from ui_CntWaveData_RGB, draws the
 * cue lines (full-height 0xF800 with black borders), then unlocks at OV_UNLOCK_SITE. That BL is
 * pointed at our code (call-site patch): we redraw inside the lock, then call the unlock. At the
 * site the caller's sp + 24 holds the pixel pointer, sp + 32 the pitch in pixels (halved at
 * 0x224f98). Guards: the function's first two words, the BL and the two words after it. */
#define OV_FILL            0x00224f30u           /* ui_Counter_FillWaveBuff_New */
#define OV_FILL_W0         0xe92d4ff0u           /* push {r4-r11, lr}   */
#define OV_FILL_W1         0xe30112f8u           /* movw r1, #0x12f8    */
#define OV_UNLOCK_SITE     0x0022516cu           /* bl DS_GR_UnlockWindow */
#define OV_SITE_NEXT0      0xe28dd02cu           /* add sp, sp, #44     */
#define OV_SITE_NEXT1      0xe8bd8ff0u           /* pop {r4-r11, pc}    */
#define OV_SP_PIXELS       24                    /* caller sp + : locked pixels (u16 *) */
#define OV_SP_PITCH        32                    /* caller sp + : pitch in pixels       */
#define DS_GR_UNLOCK       0x001565e8u           /* DS_GR_UnlockWindow(window) -> 0 ok  */
#define OV_DECKNUM         0x018712f8u           /* stDeckNum: the deck being drawn (0 / 1) */
#define OV_WINDOWS         0x01871310u           /* s_ct_wave_windowid[2]                */
#define OV_W               300
#define OV_H               34

/* ---- screen (d31): the GUI frame loop and the PLAY screen playhead ---- */
/* gui_task 0xb9d1c (CODE): pinned to core 0; per frame t0 = get_tim, ui_com_draw() (every
 * screen), elapsed; if elapsed <= 49 then dly_tsk(50 - elapsed). 50 ms = the stock 20 frames/s.
 * The call to ui_com_draw is pointed at our code (call-site patch): the frame is drawn there,
 * and our word swaps happen there too, between two frames on the GUI thread. */
#define GT_DRAW_SITE       0x000b9d4cu           /* bl ui_com_draw                  */
#define GT_DRAW_FN         0x00144a4cu           /* ui_com_draw                     */
/* the frame loop's two immediates (d31's refresh rate; d32 only reads them, research) */
#define GT_CMP_ADDR        0x000b9d60u           /* cmp r4, #49                     */
#define GT_CMP_W           0xe3540031u
#define GT_BLS_W           0x9a000008u           /* + 4: bls (the sleep)            */
#define GT_RSB_ADDR        0x000b9d8cu           /* rsb r0, r4, #50                 */
#define GT_RSB_W           0xe2640032u
#define GT_DLY_W           0xeb021b04u           /* + 4: bl dly_tsk                 */
/* ui_PLAYMODE_Set 0x1f6474 (CODE) draws the two scrolling waveforms into one 536 x 268 RGB565
 * window (pitch 1072 bytes; deck 1 rows 0-131, deck 2 rows 136-267). Per deck, from position
 * pos and length len (waveform entries): first column = 268 - pos (pos <= 268) else 0 with
 * offset pos - 268; end column = 267 + len - pos (len - pos < 268) else 536; column c shows
 * entry c - 268 + pos. Mode 3 (+0x120 / +0x64 == 3): first = pos + 268. The playhead line:
 * 2 px (columns 268-269) on every row of a deck: yellow 0xffe0 if ui_PlayGroup 0x1e6fe38 +120 / +308
 * (SLIP on), else red 0xf800 if +128 / +316, else white; drawn from three code paths, as
 * window offsets 536 (deck 1 start), 0x22800 + 728 (deck 1 end; the loop runs to equality),
 * 0x23800 + 920 (deck 2 start, 132 rows counted). The beat marks, cue marks and our 3-band
 * take their columns from the same loop. One table, one entry per instruction word: stock
 * word and which value its 12-bit immediate gets for playhead column P (screen.c). */
#define PH_STOCK_COL       268
#define PH_W               536
#define PH_SET             0x001f6474u           /* ui_PLAYMODE_Set                 */

/* ---- prof (d34, watch only): where a GUI frame's time goes, and audio underruns ---- */
/* The screen table (data) entry that holds the PLAY screen's Set; ui_com_draw calls it with blx. */
#define PROF_PLAY_SET_SLOT 0x004c4388u           /* .data: holds ui_PLAYMODE_Set    */
#define PROF_PLAY_CLR_SLOT 0x004c438cu           /* next word: its Clear 0x1f7b74   */
#define PROF_PLAY_CLR      0x001f7b74u
/* ui_com_draw: ..., NS_EventManager_Timer_Elapse_Dispatch(50) (UI timers step 50 ms per frame),
 * On_NS_MessageQueue, then DS_GR_UpdateScreen(0): dirty-rect blits, then DirectFB
 * Flip(surface, NULL, DSFLIP_WAITFORSYNC) per flagged layer (0x15ad04 mov r2, #5). */
#define PROF_UPD_SITE      0x00145b54u           /* bl DS_GR_UpdateScreen           */
#define PROF_UPD_FN        0x0015736cu
/* juce::ALSAThread::run (audio thread, cpu1): two calls of snd_pcm_writei; a negative return is an
 * error, -32 (EPIPE) an underrun = an audible dropout. */
#define PROF_WR_SITE1      0x0034d138u           /* bl snd_pcm_writei@plt           */
#define PROF_WR_SITE2      0x0034d274u
#define PROF_WR_PLT        0x0000e8c8u           /* snd_pcm_writei@plt              */

/* ---- keys: the loaded decks' key text (d35 probe, d36 live refresh) ---- */
/* UiBrowseComm_ConvInfoListToDeckList 0xe6648 copies the browse info line of kind 15 / 51 / 52 into
 * the key line (getUiPlayKeyLinePointer 0xeaf94: 0x1e2f220 + deck * 548): +8 kind (15), +32 length
 * (UTF-16 units), +34 the text (512 bytes, zeroed first). ConvertPlayTitle2Gui 0x21a8e0 (Ui_CycleTask,
 * under the semaphore in 0x1e2ab14) copies it into ui_PlayKeyData (0x1e2ab18 + deck * 548), which
 * ui_Deck_Update 0x229860 draws (+34). The title line is 0x1e2edd4 (getUiPlayTitleLinePointer). CODE. */
#define KEYS_GUI_REC       0x01e2ab18u           /* ui_PlayKeyData, deck * 548      */
#define KEYS_LINE_REC      0x01e2f220u           /* key line, deck * 548            */
#define KEYS_REC_N         548u
#define KEYS_SEM_VAR       0x01e2ab14u           /* .bss: the semaphore id          */
#define KEYS_POL_SEM       0x0013ef74u           /* pol_sem(id): 0 taken, -50 busy  */
#define KEYS_PS_W0         0xe3a01000u           /* mov r1, #0                      */
#define KEYS_PS_W1         0xeaffffc7u           /* b twai_sem 0x13ee9c             */
#define KEYS_SIG_SEM       0x0013ee2cu           /* sig_sem(id)                     */
#define KEYS_SS_W0         0xe2400001u           /* sub r0, r0, #1                  */
#define KEYS_SS_W1         0xe350001fu           /* cmp r0, #31                     */
#define KEYS_DECK_UPDATE   0x00229860u           /* ui_Deck_Update(deck) (GUI)      */
#define KEYS_DU_W0         0xe92d4ff0u           /* push {r4-fp, lr}                */
#define KEYS_DU_W1         0xe1a05000u           /* mov r5, r0                      */
/* ui_com_draw's frame loop (GUI thread): bl On_NS_MessageQueue just before DS_GR_UpdateScreen */
#define KEYS_FRAME_SITE    0x00145b4cu
#define KEYS_FRAME_FN      0x00188144u
/* d39: the browser's list lines. getUiBrowseListLinePointer 0xeb02c: 0x1e2f86c + side * 4948 + row * 548,
 * side 0-1, row 0-8; the same line layout (+8 kind = the item's type byte, +10 the second column's type,
 * +32 length, +34 UTF-16). UiBrowseComm_SetBrowseLine_LeftList 0xe4808 writes them. Ui_CycleTask 0x195960
 * / 0x195b08: when the word 0x1e2e980 is not 0 it takes the draw semaphore (0x1e2ab14), clears it, and
 * ConvertBrowseUi2Gui 0x21ac58 copies both sides (4948 bytes each) into the GUI's copy, then
 * UiNotifyDispInfoUpdate; Ui_BrowseCommTask sets it to 1 after it changes the lines (e.g. 0xfc9e8), and
 * writes the lines without that semaphore. CODE.
 * Kind 15 = a key (the info line ConvInfoListToDeckList copies for the deck, CODE); that the KEY
 * category's rows are kind 15 too is *unconfirmed* (d39 logs it). */
#define KEYS_BRW_LINE      0x01e2f86cu
#define KEYS_BRW_SIDE      4948u
#define KEYS_BRW_ROWS      9
#define KEYS_BRW_FLAG      0x01e2e980u
/* key table 0x4b7018 (.data): 24 pairs {classic, Camelot} UTF-16 pointers, in Camelot order 1A, 1B,
 * 2A ... 12B; Dsql_getNewKeyName 0x11df20 (the KEY category) reads the classic word. */
#define KEYTAB_ADDR        0x004b7018u
#define KEYTAB_STOCK(i)    (0x003e5d08u - 8u * (uint32_t)(i))
#define KEYTAB_STOCK_CAM(i) (0x003e5dc8u - 8u * (uint32_t)(i))

/* ---- keys: key names ---- */
#define GKN_ADDR           0x000fff50u           /* DBCommon_GetKeyName(key 1..24, style) -> const u16* */
#define GKN_W0             0xe2400001u           /* sub r0, r0, #1 */
#define GKN_W1             0xe3500017u           /* cmp r0, #23    */
#define DKN_ADDR           0x0011c6ccu           /* DsqlKey_GetName(keyId, void **out) -> 0 ok */
#define DKN_W0             0xe92d4070u           /* push {r4, r5, r6, lr} */
#define DKN_W1             0xe2505000u           /* subs r5, r0, #0       */

/* ---- flac: reader choice, file open, folder browsing ---- */
#define EW_ADDR            0x00040220u           /* endsWithIgnoreCase(const char*, const char*) */
#define EW_W0              0xe92d4070u
#define EW_W1              0xe1a05001u
#define EW_LR_WAV          0x0003d290u           /* return address of loadFile's ".WAV" test */
#define FO_ADDR            0x0002ec34u           /* AbstractFileReader::fileOpen(StTrackInfo const&) */
#define FO_W0              0xe92d45f0u
#define FO_W1              0xe3002694u
#define FT_ADDR            0x0021e884u           /* DBSA_file_type_check(?, const u16 *name) */
#define FT_W0              0xe92d4030u
#define FT_W1              0xe1a00001u
#define WA_ADDR            0x001c5b7cu           /* wav_analyze(ctx, info) */
#define WA_W0              0xe92d4ff0u
#define WA_W1              0xe1a05000u
#define VFS_FREAD          0x0014a2f8u           /* vfs_fread(buf, size, count, file, ctx) */
#define VFS_FSEEK          0x0014a3ccu           /* vfs_fseek(file, off, whence, ctx) */
#define VFS_FLEN           0x0014aaf4u           /* vfs_get_filelen(file, &len, ctx) */
#define WAV_VPTR           0x003a7640u           /* vtable for common::FileReadWav + 8 */
#define WAV_D1             0x00036088u           /* ~FileReadWav() */
#define WAV_D0             0x00036104u           /* deleting destructor */
#define WAV_TYPEINFO       0x003a7678u

/* ---- Modern PLAY (d21): stock UiGetPlayTime 0x000dec90 -> ui::StatWatcher::getPlayTime ----
 * The cell holds a ui::Reception (a ui::UiObjectManager made by IReceptionForMAIN::initialize_);
 * its first word is the vtable guard. UiObjectManager::init() stores the StatWatcher at +56. StatWatcher: tPlayerStat * of deck 0 / 1 at +12 / +16 (update()).
 * tPlayerStat (PlayerInnards::getStat): mode +4, total +8, elapsed +12 in ms
 * (PlayEngine::getPlayingTime: ceil(samples * 1000 / 44100)), end-of-track bit 0x20 in byte +46
 * (IPlayingStatServer::isPlaying: playing = mode 2, 5 or 6 and the bit clear). */
#define UI_MANAGER_CELL    0x0187266cu          /* ui::uiObjectManager */
#define UI_MANAGER_VT      0x0046afc0u          /* vtable for ui::Reception + 8 (d21 hw: UiObjectManager's 0x00473680 was wrong) */
#define UIM_STAT_WATCHER   56u
#define SW_STAT_DECK0      12u                  /* deck 1 at +16 */
#define PS_MODE            4u                   /* mode, total, elapsed: three words */
#define PS_END_BYTE        46u
#define PS_END_BIT         0x20u
/* d30 step 8: the slip background playhead in tPlayerStat (CODE: StatWatcher::getPlaySlipping
 * 0x2366a8 = byte +54 bit 4; StatWatcher::getPlaySlipTime 0x236740 = word +592, the same time base
 * as elapsed +12, ms: *unconfirmed* on the unit) */
#define PS_SLIP_BYTE       54u
#define PS_SLIP_BIT        0x10u
#define PS_SLIP_TIME       592u

/* ---- browse: player state, deck load records, load by id ---- */
#define TOTAL_WK           0x01e291a4u           /* stTotalWk */
#define UI_BROWSE          0x01e2f67cu           /* uiBrowse */
/* d30 step 10 (d): the stock browser's list lines (CODE: getUiBrowseListLinePointer 0xeb02c,
 * getActiveCursorNo 0xeb184, IsCursorItemTrack 0xeb588, UiBrowseComm_SetLineData 0xe6ee0).
 * Two lists (screens) of 9 lines each (line 0 = the title line, 1..8 = the rows); the active
 * list = uiBrowse +16, its cursor row (0..7) = uiBrowse + 0x68 + 4 × list; line +3 bit 3 = the
 * row is a track; +32 = text length (UTF-16 units), +34 = text (UTF-16, 256 units). No track
 * id in a line (title text and flags only). Read only; *unconfirmed* on the unit. */
#define UIB_MODE_LIST      2u                    /* uiBrowse +0: 2 = browse list on screen */
#define UIB_ACTIVE_LIST    16u
#define UIB_CURSOR         0x68u
#define UIB_LINES          0x01e2f86cu
#define UIB_LIST_STRIDE    0x1354u
#define UIB_LINE_STRIDE    0x224u
#define UIB_ROWS           8u
#define UIB_LINE_FLAGS     3u
#define UIB_LINE_TRACK     0x08u
#define UIB_LINE_LEN       32u
#define UIB_LINE_TEXT      34u
#define UIB_LINE_TEXT_MAX  256u
#define A_LOAD_BY_ID       0x00138ae4u           /* CmnFunc_CmnInfo_Local2CdjMusicDragAndDropHandler */
#define LOAD_FN_W0         0xe92d41f0u           /* its first four stock words */
#define LOAD_FN_W1         0xe1a04000u
#define LOAD_FN_W2         0xe24dd048u
#define LOAD_FN_W3         0xe1a00001u


/* ---- d40 mixer: DJM-600 style channel EQ, Beat FX on MIC / AUX, mic peak log ----
 * Addresses below: CODE, rbp 1.08, read 2026-12-01.
 * Channel EQ (EQ CURVE = EQ): MixerChannel::updateFilter 0x7920c calls the active EQ object (+168)
 * through vtable +8; for an Equalizer that is execute 0x9a458 (vtable word 0x3ceed0). execute loads
 * the MID table from literal 0x9a99c (ldr at 0x9a480 and 0x9a964), LOW = MID + 0x1400 (add at 0x9a494
 * and 0x9a978), HI from literal 0x9a9a0 (ldr at 0x9a49c and 0x9a984), at the start of every block,
 * and calls secondOrder_IIRFilter::setCoefficients (a plain 5-float copy, 0x74528) for each band at
 * every block end. So a new table pointer takes effect from the next block. Rows: 256 x {b0 b1 b2
 * a1 a2}, y = b0x + b1x1 + b2x2 - a1y1 - a2y2 (direct form I, operate 0x75190). The isolator and the
 * mic EQ have their own tables and are not touched. AUX runs no EQ (AuxChannel::update 0x76af4). */
#define EQ_LIT_MIDLOW      0x0009a99cu           /* .word EqualizerCurveMid441 (LOW follows at +0x1400) */
#define EQ_LIT_HI          0x0009a9a0u           /* .word EqualizerCurveHigh441                    */
#define EQ_TAB_HI          0x003caac0u           /* stock values of the two words                  */
#define EQ_TAB_MID         0x003cbec0u
#define EQ_TAB_LOW         0x003cd2c0u           /* = EQ_TAB_MID + EQ_LOW_OFF                      */
#define EQ_LOW_OFF         0x1400u
#define EQ_ROWS            256
#define EQ_VT_EXEC         0x003ceed0u           /* Equalizer vtable +8 = execute (identity only)  */
#define EQ_FN_EXEC         0x0009a458u
#define EQ_LD_MID1         0x0009a480u           /* ldr ip, [pc, #1300] (-> 0x9a99c)               */
#define EQ_LD_MID1_W       0xe59fc514u
#define EQ_ADD_LOW1        0x0009a494u           /* add ip, ip, #0x1400                            */
#define EQ_ADD_LOW_W       0xe28ccb05u
#define EQ_LD_HI1          0x0009a49cu           /* ldr ip, [pc, #1276] (-> 0x9a9a0)               */
#define EQ_LD_HI1_W        0xe59fc4fcu
#define EQ_LD_MID2         0x0009a964u           /* ldr ip, [pc, #48]   (-> 0x9a99c)               */
#define EQ_LD_MID2_W       0xe59fc030u
#define EQ_ADD_LOW2        0x0009a978u
#define EQ_LD_HI2          0x0009a984u           /* ldr ip, [pc, #20]   (-> 0x9a9a0)               */
#define EQ_LD_HI2_W        0xe59fc014u
/* Beat FX channel: ui::MasterInnards::onEv_BeatEffectCh(SW_BFX_CH) 0x2bf57c (vtable slot 12) accepts
 * 1, 5, 0 and returns for anything else (0x2bf57c...0x2bf5a0); accepted values go to
 * DjEngineIF::setBeatEffectSelectChannel (0x2bf5d4) and are stored at MasterInnards +64. It is the
 * only caller of setBeatEffectSelectChannel in rbp. MixerEngine::MixerEngine gives the MicChannel
 * select id 2 (0x54094 / 0x540ac) and the AuxChannel 6 (0x54138); each update runs
 * operateBeatEffect on its own buffer when getBeatEffectSelectChannel() equals its id (mic 0x78944,
 * aux 0x76c3c). Which switch position sends 0 / 1 / 5: *unconfirmed* (logged). */
#define MSI_SLOT_BFXCH     (MSI_VPTR + 12 * 4)   /* ui::MasterInnards::onEv_BeatEffectCh           */
#define MSI_ORIG_BFXCH     0x002bf57cu
#define MSI_BFXCH          64u                   /* MasterInnards: last accepted SW_BFX_CH         */
#define A_DJ_SETBFXSEL     0x0004a5e8u           /* DjEngineIF::setBeatEffectSelectChannel(sel)    */
#define BFXSEL_W2          0xe59f4090u           /*   ldr r4, [pc, #144] */
#define BFXSEL_W3          0xe5940000u           /*   ldr r0, [r4]       */
#define A_DJ_GETBFXSEL     0x0004a698u           /* DjEngineIF::getBeatEffectSelectChannel() const */
#define GETBFXSEL_W2       0xe5940000u           /*   ldr r0, [r4]       */
#define GETBFXSEL_W3       0xe3500000u           /*   cmp r0, #0         */
#define BFXSEL_MIC         2                     /* MicChannel select id (CODE)                    */
#define BFXSEL_AUX         6                     /* AuxChannel select id (CODE)                    */
#define DJ_CH_MIC          2                     /* EnMixerChannel of the mic (MicChannel ctor r1 = 2, CODE) */
/* Mic EQ: MicChannel::update 0x78818 runs +412's vtable +28 on buffer +28 (0x788c4, object
 * *unconfirmed*), then the TwoBandEqualizer (+168) execute(+28 -> +32) (0x788e0), then
 * MicTalkOver::operate. TwoBandEqualizer vtable 0x3d24a8, execute at +8+8. */
#define TBEQ_VPTR          0x003d24b0u           /* vtable 0x3d24a8 + 8                            */
#define TBEQ_SLOT_EXEC     0x003d24b8u
#define TBEQ_ORIG_EXEC     0x0009be20u

/* ---- d41: ISOLATOR to +12 dB (EQ CURVE = ISOLATOR), with eqcurve = djm600 (CODE, read 2026-12-01) ----
 * InputChannel ctor 0x77424-0x77450: every input except the mic (+20 id == 2) gets an Isolator
 * (new 0x70, ctor 0x9b5d0) at +172 and an Equalizer at +176; +168 = the active one (boot: Isolator).
 * Isolator ctor: vptr 0x3cf770 at +0 and +96 = vptr + 0x30 = IsolatorGainCurve 0x3cf7a0 (0x9b5f4,
 * 0x9b5f8). No other Isolator method writes +96 (initialize, assignReset, initResources,
 * changeBufferSize, read 2026-12-01). Readers: volumeConvert 0x9b3b0 (vtable +0x2c; ldr ip, [r0,
 * #0x60] at 0x9b3bc) turns the knob value (0..1, round(v * 255)) into the band's gain target
 * through +96; convertVolumeToGain 0x9ba9c (ldr r3, [r0, #0x60] at 0x9baa8). execute 0x9b148 only
 * ramps toward the target (no clamp). InputChannel::changeEqualizerMode 0x784fc swaps +168 between
 * +172 / +176 (no new object) and calls volumeConvert for the three bands, so a UTILITY EQ CURVE
 * change re-reads +96. changeEqualizerMode is called from MixerChannel::updateFilter (0x7960c), on
 * the audio path. Stock table: 0.0 at step 0, exactly 1.0 at steps 124-131, rising to 1.9952623
 * (+6.0 dB) at 254-255. +16 / +20 / +24 = the knob values of bands 0 / 1 / 2 (changeEqualizerMode
 * stores them there and passes the same band index to volumeConvert, 0x785d8-0x78618). */
#define IC_EQ_ACTIVE       168u                  /* InputChannel: the active EQ object             */
#define IC_ISO             172u                  /* InputChannel: its Isolator                     */
#define ISO_VPTR           0x003cf770u           /* vtable for mixerengine::Isolator (0x3cf768) + 8 */
#define ISO_GAINTAB        96u                   /* Isolator: float[256] gain table pointer        */
#define ISO_VOL            16u                   /* Isolator: knob values 0..1 of bands 0-2        */
#define ISO_SLOT_VOLCONV   0x003cf79cu           /* vtable +0x2c = volumeConvert(band, float)      */
#define ISO_FN_VOLCONV     0x0009b3b0u
#define ISO_VOLCONV_LD     0x0009b3bcu           /*   ldr ip, [r0, #0x60]                          */
#define ISO_VOLCONV_LD_W   0xe590c060u
#define ISO_CVG_LD         0x0009baa8u           /* convertVolumeToGain: ldr r3, [r0, #0x60]       */
#define ISO_CVG_LD_W       0xe5903060u
#define ISO_TAB_STOCK      0x003cf7a0u           /* IsolatorGainCurve                              */
#define ISO_ROWS           256
#define ISO_UNITY_FIRST    124                   /* steps 124..131 exactly 1.0f                    */
#define ISO_UNITY_LAST     131
#define ISO_TOP_W          0x3fff64c1u           /* steps 254 and 255: 1.9952623f (+6.0 dB)        */

/* ---- d42: pmwatch, read-only standby diagnostic (src/mods/pmwatch; read 2026-12-02, CODE) ----
 * Screen saver: ui::IUiObjManager::getScreenSaverManager 0x28d2fc returns *(*(0x1872d70 + 0x110)
 * + 0x78) (same first two words as getPowerManager). The object's vptr is ui::ScreenSaverManager's
 * (vtable 0x478e78 + 8). uif::IScreenSaverManager: permitters array +0x50, count +0x58
 * (regPermitter 0x242b5c), cached answer byte +0x5c, its UiTimer at +0x30 (UiTimer: +8 start time
 * low word from juce::Time::currentTimeMillis, +16 period; regTimer 0x24718c sets both,
 * stopTimerInternal 0x24757c zeroes the period). notifyPermissionChanged 0x242c24 calls every
 * permitter's isScreenSaverPermitted(bool&) (vtable +8): any "no" stops the timer; all "yes" starts it
 * if stopped, with 300,000 ms, or 6,000,000 ms when any permitter set its bool. onKey 0x2430bc
 * on key ops 0 (press), 4 (rotate) and 5 (analog), id 0x8001 skipped: if the timer is stopped it
 * first calls its own vtable +8 (notifyScreenSaverMode(false)); then, with the setting on and the
 * cached answer yes, it (re)starts the timer (its period, or 300,000 ms if stopped). Auto standby:
 * uif::IPowerManager (vptr ui::PowerManager 0x478ea8 + 8): permitters +0x68, count +0x70, capacity
 * +0x6c, isAutoStandbyPermitted 0x241d9c (all must say yes); its UiTimer at +0x48 (start +0x50,
 * period +0x58); onKey 0x24318c returns at once while byte +0x8c is set, else restarts the timer
 * only while it runs (period > 0), on ops other than 0 (op 5 only with key +20 set), then hands
 * the key to the screen saver's onKey. regPermitter stores the new count before the element and
 * frees the old array on a grow (runtime adds: demo mode and test mode add an Illuminator). The permitter
 * functions below are pure reads (each read 2026-12-02); IScreenSaverManager::isScreenSaverPermitted
 * 0x242fec is NOT used (it writes +0x5c). */
#define A_SSM_GET          0x0028d2fcu           /* ui::IUiObjManager::getScreenSaverManager()     */
#define SSM_VPTR           0x00478e80u
#define PM_VPTR            0x00478eb0u
#define SSM_PERM           0x50u
#define SSM_NPERM          0x58u
#define SSM_CAP            0x54u                 /* array capacity (regPermitter grows it with realloc) */
#define SSM_CACHED         0x5cu
#define SSM_T_START        0x38u                 /* +0x30 UiTimer: +8 */
#define SSM_T_PERIOD       0x40u                 /* +0x30 UiTimer: +16; > 0 = running */
#define PM_PERM            0x68u
#define PM_NPERM           0x70u
#define PM_CAP             0x6cu
#define PM_T_START         0x50u                 /* +0x48 UiTimer: +8 */
#define PM_T_PERIOD        0x58u
/* permitter calls (vtable +8): non-virtual thunk (sub r0, r0, #adj; b func) and the function */
#define PW_THUNK_W1        0xeaffffffu           /* b <next word> */
#define SS_PLAYER_THK      0x002696bcu           /* ui::Player::isScreenSaverPermitted(bool&), adj 0xc8 */
#define SS_PLAYER_THK_W0   0xe24000c8u
#define SS_PLAYER_FN       0x002696c4u
#define SS_PLAYER_W0       0xe92d40f8u
#define SS_PLAYER_W1       0xe2805f73u
#define SS_MIXER_THK       0x00247930u           /* ui::Mixer, adj 0x80: returns byte +0x138 */
#define SS_MIXER_THK_W0    0xe2400080u
#define SS_MIXER_FN        0x00247938u
#define SS_MIXER_W0        0xe5d00138u
#define SS_MIXER_W1        0xe12fff1eu
#define SS_PCC_THK         0x002627ecu           /* ui::PcController, adj 0x4c: no if +0x70, else !+0x71 */
#define SS_PCC_THK_W0      0xe240004cu
#define SS_PCC_FN          0x002627f4u
#define SS_PCC_W0          0xe5d03070u
#define SS_PCC_W1          0xe3530000u
#define SS_TEST_THK        0x002813a8u           /* ui::TestMode, adj 0x6c: always no */
#define SS_TEST_THK_W0     0xe240006cu
#define SS_TEST_FN         0x002813b0u
#define SS_TEST_W0         0xe3a00000u
#define SS_TEST_W1         0xe5c10000u
#define AS_PLAYER_THK      0x0026973cu           /* ui::Player::isAutoStandbyPermitted, adj 0xc0 */
#define AS_PLAYER_THK_W0   0xe24000c0u
#define AS_PLAYER_FN       0x00269744u
#define AS_PLAYER_W0       0xe92d4010u
#define AS_PLAYER_W1       0xe1a04000u
#define AS_MIXER_THK       0x00247914u           /* ui::Mixer, adj 0x78: no if +0xc0 bit 1, else +0x138 */
#define AS_MIXER_THK_W0    0xe2400078u
#define AS_MIXER_FN        0x0024791cu
#define AS_MIXER_W0        0xe5d030c0u
#define AS_MIXER_W1        0xe3130002u
#define AS_WIFI_THK        0x0023d404u           /* ui::Wifi, adj 0x40 */
#define AS_WIFI_THK_W0     0xe2400040u
#define AS_WIFI_FN         0x0023d40cu
#define AS_WIFI_W0         0xe5903078u
#define AS_WIFI_W1         0xe3530000u
#define AS_USB_THK         0x00293688u           /* ui::UsbStorageManager, adj 0x4c: yes if +0x88 == 0 */
#define AS_USB_THK_W0      0xe240004cu
#define AS_USB_FN          0x00293690u
#define AS_USB_W0          0xe5900088u
#define AS_USB_W1          0xe2700001u
#define AS_PCC_THK         0x002627d8u           /* ui::PcController, adj 0x44: !+0x69 */
#define AS_PCC_THK_W0      0xe2400044u
#define AS_PCC_FN          0x002627e0u
#define AS_PCC_W0          0xe5d00069u
#define AS_PCC_W1          0xe2200001u
#define AS_TEST_THK        0x00281398u           /* ui::TestMode, adj 0x64: always no */
#define AS_TEST_THK_W0     0xe2400064u
#define AS_TEST_FN         0x002813a0u
#define AS_TEST_W0         0xe3a00000u
#define AS_TEST_W1         0xe12fff1eu
#define AS_ILLUM_THK       0x002edf38u           /* uif::Illuminator, adj 0x8c: always no */
#define AS_ILLUM_THK_W0    0xe240008cu
#define AS_ILLUM_FN        0x002edf40u
#define AS_ILLUM_W0        0xe3a00000u
#define AS_ILLUM_W1        0xe12fff1eu
/* ui::Player: the permitters ask a tPlayerStatEx at +0x1cc for its mode (vtable +8 =
 * getMode 0x2717ec: 1 if byte +0x265 bit 3, else word +4). Modes 1 / 5 / 6 -> no; mode 2 -> yes
 * only with bit 5 of Player byte +0x1fa; other -> yes. The bool = mode > 1. What the modes and
 * bit 5 mean: *unconfirmed*. ui::Mixer: +0x138 = 1 when the four level-LED values are all 0
 * (checkLedStat 0x248920-0x248960, which then notifies both managers); +0xc0 bit 1 blocks auto
 * standby (meaning *unconfirmed*). */
#define PL_STAT            0x1ccu
#define PL_STAT_GETMODE    0x002717ecu
#define PL_STAT_GM_W0      0xe5d03265u
#define PL_STAT_GM_W1      0xe3130008u
#define PL_STAT_FLAGS      0x265u
#define PL_STAT_MODE       4u
#define PL_SS_BITS         0x1fau
#define MX_SS_OK           0x138u
#define MX_AS_FLAGS        0xc0u

/* ---- midiso: the AUX knob as a mid isolator after the channel EQ (src/mods/midiso) ----
 * MixerChannel::updateFilter 0x7920c calls the active EQ object (+168) through its vtable +8; on
 * EQ CURVE = EQ that object is an Equalizer and the slot holds execute 0x9a458 (EQ_VT_EXEC above,
 * CODE). The Equalizer's vptr is the slot - 8 = 0x3ceec8: the same layout as the TwoBandEqualizer
 * (vptr 0x3d24b0, execute slot vptr + 8) and the Isolator (vptr 0x3cf770, volumeConvert at
 * vptr + 0x2c) -- *unconfirmed* for the Equalizer: the module only counts objects with another
 * vptr and passes them on untouched. The arguments are taken to be those of every other
 * mixerengine execute the mods wrap (TwoBandEqualizer, Color FX, Beat FX): (this, const Float2 *in,
 * Float2 *out, int frames), 44.1 kHz -- *unconfirmed* for the Equalizer; the module runs only
 * when this, in and out are plausible pointers and 0 < frames <= 4096, and logs the first block.
 * With EQ CURVE = ISOLATOR the Equalizer is not run, so the mid isolator does nothing. */
#define EQ_VPTR            0x003ceec8u           /* EQ_VT_EXEC - 8: Equalizer vptr (*unconfirmed*)  */
#define MIDISO_FS          44100.0f              /* mixer rate (EQ600_FS; the stock EQ tables are for it) */

/* ---- riser: a noise wash on a mic EQ knob, into the master (src/mods/riser) ----
 * The knob: the physical MIC LEVEL pot is analog on the XDJ-RR -- the firmware never sees it
 * (CODE, confirmed on the unit, PR #10: onEv_Trim MIC_SLOT_TRIM never fires for it, and the
 * MicChannel TRIM word at +192 stays 0.500 whatever the pot does; observe logged every mic knob).
 * The two mic tone knobs do send events and keep sending them with the MIC switch OFF (fxeq uses
 * them that way): MIC_SLOT_EQHI (onEv_EqHi) and MIC_SLOT_EQLOW (onEv_EqLow), value as float bits
 * 0..1 (CODE). The riser rides one of them (riser_knob = hi default / lo); fxeq uses both, so the
 * two can't share a knob. The mic's status: DJIF_GETVALID(dj, DJ_CH_MIC) 0 = OFF (CODE, confirmed
 * on the unit). The sound goes in through the Beat FX block hook
 * (OP_ADDR): operateBeatEffect runs once per block on the buffer of the channel the Beat FX is
 * set to (CODE, see "Beat FX channel" above). The riser adds to it only while that is the master.
 * Which select value the panel's MASTER position sends: one of 0 / 1 / 5 (CODE: the handler
 * accepts only these); 0 and 1 are most likely CH1 and CH2, so MASTER = 5 -- *unconfirmed*,
 * `riser_sel` in RRMODS.txt overrides it, and the module logs every select it sees. Whether that
 * buffer is before or after the master level: *unconfirmed* (the riser has its own ceiling). */
#define RISER_SEL_MASTER   5                     /* *unconfirmed*, see above                        */
#define RISER_FS           44100.0f

#endif
