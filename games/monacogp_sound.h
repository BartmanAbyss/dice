#pragma once

// 96598-P: analog part of the sound board (sheets D-1 to D-7, "monaco gp.pdf" pages 21-27). See chips/analog.h for the format.
//
// The pin tables and notes on each circuit of https://github.com/pippazzu/MonacoGP_MiSTer (GPL v3) were a great help.
// These values are not from the schematic, but the result of their comparisons with recordings and photos of real boards:
// R10, R190, the upper limit of IC14 and IC28, C106 and the positions of VR1-VR7. The delay of IC40a is from recordings, too.

// Logic signals, pins of ANALOG_BOARD
enum MonacoSoundPins
{
	SND_ACCE_A = 1, SND_ACCE_B, SND_ACCE_C, SND_ACCE_D, // IC57, IC48
	SND_LAG,          // IC47,12
	SND_SHIFT,        // inverted SHIFT A
	SND_MY_CAR,       // IC57, MY CAR SOUND ON
	SND_EXPLO1,       // IC61,13
	SND_EXPLO2,       // IC61,5
	SND_SKID,         // IC67,6
	SND_EX_CP,        // pad 14
	SND_MUTE,         // IC57,4
	SND_BACK_STB,     // IC57,6
	SND_RESCUE,       // pad P
	SND_SLIP,         // IC56,6
	SND_CAR1,         // IC59,13
	SND_CAR2,         // IC59,5
	SND_SPEED_67,     // IC36,7+9
	SND_SPEED_05,     // IC47,8
	SND_NOTE_A,       // IC21,7 (IC13)
	SND_NOTE_B,       // IC21,6
	SND_NOTE_C,       // IC21,5
	SND_NOTE_H,       // IC21,9 (IC48)
	SND_NOTE,         // 74123, 13
	SND_TEMPO,        // IC27,11

	SND_CAR1_FAR = 41, // IC29,2
	SND_CAR2_FAR,     // IC29,13
	SND_TEMPO_CAP,    // IC27,12
};

static const char* const monacogp_sound = R"(
V v12 12
V vcc 5
V v6 6          * R53, R54, C6, C7 on sheet D-5
V vmc 5.53      * control pin of the MC3340, behind 4.7K

*******************************************************************************
* Oscillator of the engines: integrator, schmitt trigger, and a transistor that reverses its direction
*******************************************************************************
.sub ENGINE cv out ri c rc
R 1 cv m ri
R 2 cv p 51k
R 3 p 0 51k
C 1 m out c
A 1 p m out 0.02 10.5
R 4 m tc rc
Q 1 tc tb 0
R 5 tb 0 2.2k
X 2 sp out so 0.02 10.5
R 6 v6 sp 51k
R 7 so sp 100k
R 8 so sd 10k
D 1 sd tb
.end

*******************************************************************************
* D-3: my car
*******************************************************************************
O ba 1
O bb 2
O bc 3
O bd 4
R R316 v12 ba 1k
R R315 v12 bb 1k
R R314 v12 bc 1k
R R313 v12 bd 1k
R R297 ba dac 390k
R R296 bb dac 220k
R R295 bc dac 100k
R R294 bd dac 51k
R R298 v12 dac 390k
A IC49c dac f8 f8 0.02 10.5

* the speed changes slowly, faster at high speed, and goes down faster
R R299 f8 d21k 33k
D D21 lag d21k
R R300 f8 lag 150k
O ctl12 5
R R310 v12 ctl12 4.7k
S IC54d f8 s10 ctl12
R R302 s10 lag 68k
C C62 lag 0 47u
A IC50d lag f14 f14 0.02 10.5

* gear
O shinv 6
R R303 f14 n10 220k
R R301 n10 shinv 470k
A IC50c n10 cv cv 0.02 10.5
A IC51d cv t51 t51 0.02 10.5

U CELL1 ENGINE cv o51a 150k 7270p 68k
U CELL2 ENGINE cv o50a 270k 4700p 120k
U CELL3 ENGINE cv o49a 220k 0.022u 100k

D D24 o50a bus
D D22 o49a bus
R R325 bus 0 10k
C C64 bus mcin 10u
C C66 o51a c66r 22u
R R304 c66r i51n9 10k
R R306 con i51n9 10k
R R305 t51 i51p10 10k
D D27 i51p10 clmp
D D28 clmp i51p10
R R341 v12 clmp 680
R R342 clmp 0 330
A IC51c i51p10 i51n9 con 0.02 10.5
M IC52 mcin con mcout

O ctl5 7
R R357 v12 ctl5 4.7k
S IC54b mcout swo ctl5
R R356 v12 swo 51k
R R355 swo 0 51k
C C72 swo mixr 22u
R R411 mixr sum 100k

*******************************************************************************
* D-4: noise, explosion
*******************************************************************************
N noise 3 10.5      * S2688 (IC62)
C C79 noise n79 1u
R R361 n79 i63m9 150k
R R362 i63m9 namp 51k
A IC63c v6 i63m9 namp 0.02 10.5

C C93 namp n93 4.7u * 540 Hz
R R395 n93 bpux 4.7k
R R396 bpux 0 27k
C C95 bpux i63m6 0.01u
C C96 bpux bpu 0.01u
R R391 i63m6 bpu 220k
A IC63b v6 i63m6 bpu 0.02 10.5

C C92 namp n92 4.7u * 130 Hz
R R388 n92 bplx 4.7k
R R389 bplx 0 8.2k
C C91 bplx i63m2 0.047u
C C90 bplx bpl 0.047u
R R387 i63m2 bpl 220k
A IC63a v6 i63m2 bpl 0.02 10.5

O q1 8
R R377 vcc q1 330
D D30 q1 envu
C C77 envu 0 10u
R R374 envu 0 330k
O q2 9
R R376 vcc q2 330
D D31 q2 envl
C C78 envl 0 10u
R R375 envl 0 1M
A IC66d envu fu fu 0.02 10.5
A IC64d envl fl fl 0.02 10.5
R R368 v12 vb 8.2k
R R366 vb 0 3.9k
R R367 fu i66m9 10k
R R369 i66m9 conu 10k
A IC66c vb i66m9 conu 0.02 10.5
R R363 fl i64m9 10k
R R364 i64m9 conl 10k
A IC64c vb i64m9 conl 0.02 10.5

C C82 bpu n82 1u
R R397 n82 mciu 33k
M IC65 mciu conu mcou
C C83 mcou n83 1u
R R365 n83 i66m2 150k
C C98 bpl n98 1u
R R398 n98 mcil 33k
M IC71 mcil conl mcol
C C99 mcol n99 1u
R R397b n99 i66m2 100k
R R400 i66m2 expo 1M
A IC66a v6 i66m2 expo 0.02 10.5
C C100 expo n100 10u
R R401 n100 sum 220k

*******************************************************************************
* D-4: skidding
*******************************************************************************
R R392 v6 i64p5 51k
R R393 tri_o i64p5 100k
R R394 tri_o c94 6.8k
C C94 c94 0 10u
X IC64b i64p5 c94 tri_o 0.02 10.5
A IC64a c94 tri tri 0.02 10.5
C C80 noise n80 1u
R R385 n80 i63m13 100k
R R390 tri i63m13 68k
R R386 i63m13 o63d 10k
A IC63d v6 i63m13 o63d 0.02 10.5
C C81 o63d ctl555 33u
I skid 10 0.2 3.4
R R383 vcc dis 47k
R R384 dis thtr 47k
C C89 thtr 0 4700p
T IC70 thtr ctl555 out555 dis skid vcc
R R405 out555 n404 10k
R R404 n404 0 10k
C C101 n404 n101 10u
R R403 n101 sum 220k

* D-4: extended play
I excp 11 0.2 5
C C102 excp n402 2.2u
R R402 n402 sum 220k

*******************************************************************************
* D-1: slippery zone. Noise through a narrow filter, its frequency goes up and down
*******************************************************************************
C C68 noise n68 1u
R R345 n68 n105 10k
C C105 n105 0 0.1u
R R350 n105 na 10k
C C71 na i53m2 0.022u
C C70 na o53_1 0.022u
R R348 i53m2 o53_1 220k
A IC53a v6 i53m2 o53_1 0.02 10.5
G R349 na 0 o53_14
C C69 o53_1 n69 2.2u
R R347 n69 i53m6 33k
R R346 i53m6 o53_7 100k
A IC53b v6 i53m6 o53_7 0.02 10.5
O c54 15
R R352 v12 c54 10k
S IC54 o53_7 sw c54
R R353 v12 sw 51k
R R354 sw 0 51k
C C73 sw n73 2.2u
R R412 n73 sum 51k
R VR7a v12 w7 16.66k
R VR7b w7 0 3.34k
R R351 w7 i53p10 1k
R R307 o53_8 i53p10 100k
R R309 o53_8 c63 10k
C C63 c63 0 22u
X IC53c i53p10 c63 o53_8 0.02 10.5
A IC53d c63 o53_14 o53_14 0.02 10.5

*******************************************************************************
* D-2: siren of the rescue car. Loudness at the back of the car, and then in front
*******************************************************************************
I resc 14 0.2 3.4
R R280 resc t15b 2.2k
Q TR15 t15c t15b 0
R R243 v12 i42p3 10k
R R281 i42p3 t15c 10k
R R249 v12 n249 8.2k
R R250 n249 0 3.3k
R R247 n249 i42p10 1k
R R246 i42p10 o42_8 100k
X IC42c i42p10 env_r o42_8 0.02 10.5
R R248 o42_8 i42p12 10k
R R242 v12 i42p12 10k
R R241 o42_1 i42p13 1k
R R240 i42p13 o42_14 100k
X IC42d i42p12 i42p13 o42_14 0.02 10.5 1
R R245 o42_14 i42p2 1k
R R244 i42p2 o42_1 100k
X IC42a i42p3 i42p2 o42_1 0.02 10.5
D D18 o42_1 n18
R R283 n18 i42p6 51k
R R282 i42p6 n17 82k
D D17 n17 o42_1
A IC42b v6 i42p6 env_r 0.02 10.5
C C53 env_r i42p6 16.5u 4.5

R R252 v12 n252 6.8k
R R255 n252 0 4.7k
R R254 n252 i43p12 1k
R R253 i43p12 o43_14 100k
X IC43d i43p12 env_r o43_14 0.02 10.5
C C55 o43_14 q 0.68u
R R251 q 0 10k
D D32 0 q
R R284 q i43p3 10k
R R285 i43p3 o43_1 100k
X IC43a i43p3 v6 o43_1 0.02 10.5
R R258 v12 i43p10 10k
R R259 i43p10 o44_14 10k
R R257 o43_7 i43p9 1k
R R256 i43p9 o43_8 100k
X IC43c i43p10 i43p9 o43_8 0.02 10.5 1
R R287 v12 i43p5 10k
R R286 i43p5 o43_1 10k
R R288 o43_8 i43p6 1k
R R289 i43p6 o43_7 100k
X IC43b i43p5 i43p6 o43_7 0.02 10.5
D D20 o43_7 n20
R R291 n20 i44p2 10k
R R290 i44p2 n19 220k
D D19 n19 o43_7
A IC44a v6 i44p2 env_f 0.02 10.5
C C56 env_f i44p2 23.5u 4.5
R R264 v12 n264 8.2k
R R263 n264 0 3.3k
R R260 n264 i44p12 1k
R R261 i44p12 o44_14 100k
X IC44d i44p12 env_f o44_14 0.02 10.5

R R239 v12 v28 8.88k
R R238 v28 0 2.7k
R R237 env_r i40p10 100k
R R236 v28 i40p10 51k
A IC40c i40p10 con41 con41 0.02 10.5
R R262 env_f i44p10 100k
R R265 v28 i44p10 51k
A IC44c i44p10 con45 con45 0.02 10.5

* two tones
R R268 v12 d555 10k
R R269 d555 th555 680k
C C47 th555 0 0.68u
T IC39 th555 c555 o555 d555 vcc v12
R R230 w nw15 22k
D D15 nw15 o555
R R233 v12 w 3.9k
R R235 w 0 12k
R R232 w i40p13 30k
R R234 w i40p12 51k
R R416 i40p12 0 51k
R R231 i40p13 t16c 680
Q TR16 t16c t16b 0
R R270 t16b 0 2.2k
D D16 n16 t16b
R R271 o40_1 n16 10k
A IC40d i40p12 i40p13 siren 0.02 10.5
C C49 siren i40p13 0.033u
R R272 v6 i40p3 51k
R R273 i40p3 o40_1 100k
* The pitch depends on how long TR16 stays on after the ramp has reached its top. 26 us is fitted to recordings of two machines
* (488/544 and 495/528 Hz, ours is 496/532). Calculated from the slew rate it would be 18 us, that's 568/603 Hz
X IC40a i40p3 siren o40_1 0.02 10.5 0 26u

C C51 siren mc41i 2.2u
M IC41 mc41i con41 mc41o
C C59 siren mc45i 1u
M IC45 mc45i con45 mc45o

* back speaker. DIP switch 2 is closed, so that it is also in the front speaker
C C52 mc41o n52 2.2u
R R276 n52 i40p6 18k
R R277 i40p6 o40_7 22k
A IC40b v6 i40p6 o40_7 0.02 10.5
C C50 o40_7 n50 10u
R R274 n50 z 1k
R R279 z 0 11k     * with the input of the amplifier
R R275 z n275 50
O n275 13
C C114 z n114 2.2u
R R424 n114 sum 100k

C C58 mc45o n58 2.2u
R R292 n58 i44p6 10k
R R293 i44p6 o44_7 100k
A IC44b v6 i44p6 o44_7 0.02 10.5
C C60 o44_7 n60 2.2u
R R410 n60 sum 220k

)" R"(
*******************************************************************************
* D-6: other cars
*******************************************************************************
.sub OTHERCAR cv snd rt rb
U CELL1 ENGINE cv o1 150k 7270p 68k
U CELL2 ENGINE cv o2 270k 4700p 120k
U CELL3 ENGINE cv o3 220k 0.022u 100k
C 1 o1 con 22u
R 1 v12 con rt
R 2 con 0 rb
R 3 vmc con 4.7k
D 1 o2 bus
D 2 o3 bus
R 4 bus 0 10k
C 2 bus mcin 10u
M 1 mcin con snd
.end
U NO1 OTHERCAR cv1 snd1 10k 330
U NO2 OTHERCAR cv2 snd2 10k 3.3k

*******************************************************************************
* D-7: distance of the other cars. The ramps start when a car appears and go down, faster at high speed.
* The sound is loudest in between
*******************************************************************************
O o67 18
R R124 feed o67 1.5k
O o47 19
R R169a feed o47 1.2k
R R125 v12 feed 1k
R R151 v12 ref14 10k
R R127 ref14 0 10k
C C30 ref14 0 22u
R R126 feed i14m 33k
C C28 i14m r14 11u
A IC14 ref14 i14m r14 1.5 12
R R150 feed i28m 33k
C C31 i28m r28 11u
A IC28 ref14 i28m r28 1.5 12
I q59a 16 0.2 3.4
I q59b 17 0.2 3.4
R R173 i14m t12c 100
Q TR12 t12c t12b 0
R R228 q59a t12b 10k
R R228b t12b 0 10k
R R172 i28m t13c 100
Q TR13 t13c t13b 0
R R227 q59b t13b 10k
R R226 t13b 0 10k
R R130 v12 ref130 5.1k
R R131 ref130 0 6.8k
R R132 r14 i15m6 100k
R R133 u1 i15m6 47k
A IC15b ref130 i15m6 u1 0.02 10.5
R R128 r28 i15m2 100k
R R129 u2 i15m2 47k
A IC15a ref130 i15m2 u2 0.02 10.5

R R161 v12 refa 10k
R R157a refa 0 5.1k
R R147 v12 refb 6.8k
R R122 refb 0 2.7k
R R140 v12 refc 5.93k
R R119 refc 0 3.3k
R R141 v12 refd 5.1k
R R116 refd 0 1k
R R162 u1 i17m6 10k
R R163 s1a i17m6 5.1k
A IC17b refa i17m6 s1a 0.02 10.5
R R148 refb i17m2 51k
R R158 s1b i17m2 51k
R R159 u1 i17p3 3.3k
R R160 i17p3 0 6.8k
A IC17a i17p3 i17m2 s1b 0.02 10.5
R R138 u2 i17m9 10k
R R139 s2a i17m9 5.1k
A IC17c refa i17m9 s2a 0.02 10.5
R R123 refb i17m13 51k
R R134 s2b i17m13 51k
R R135 u2 i17p12 3.3k
R R136a i17p12 0 6.8k
A IC17d i17p12 i17m13 s2b 0.02 10.5
R R145 u1 i16m6 10k
R R146 s1c i16m6 10k
A IC16b refc i16m6 s1c 0.02 10.5
R R143 u1 i16p3 51k
R R136b i16p3 refd 51k
A IC16a i16p3 s1d s1d 0.02 10.5
R R120 u2 i16m9 10k
R R121 s2c i16m9 10k
A IC16c refc i16m9 s2c 0.02 10.5
R R118 u2 i16p12 51k
R R117 i16p12 refd 51k
A IC16d i16p12 s2d s2d 0.02 10.5

* the larger one of both
.sub MAXIMUM a b out
R 1 a p 2.2k
R 2 o p 100k
K 1 p b o
R 3 v12 o 2.2k
K 2 v6 o on
R 4 v12 on 2.2k
S 1 a wa o
R 5 wa f 10k
S 2 b wb on
R 6 wb f 10k
A 1 f out out 0.02 10.5
.end
U IC31a MAXIMUM s1a s1b con20
U IC30a MAXIMUM s1c s1d con19
U IC31c MAXIMUM s2a s2b con34
U IC30c MAXIMUM s2c s2d con33

* the pitch depends on it, too
R R197 con20 i18m9 100k
R R198 cv1 i18m9 100k
R R192 v12 r192 5.1k
R R191 r192 0 5.6k
A IC18c r192 i18m9 cv1 0.02 10.5
R R188 con34 i18m13 100k
R R187 cv2 i18m13 100k
R R189 v12 r189 5.6k
R R190 r189 0 6.8k
A IC18d r189 i18m13 cv2 0.02 10.5

R R157b v12 ref33 3.3k
R R156 ref33 0 3.3k
R R152 v12 r152 10k
R R153 r152 0 10k
R R176 u1 c29p7 2.2k
R R177 c29a c29p7 100k
K IC29a c29p7 ref33 c29a
R R178 v12 c29a 2.2k
K IC29b r152 c29a c292
R R174 vcc c292 4.7k
H c292 41 1.3 1.5
R R154 u2 c29p9 2.2k
R R154b c29c c29p9 100k
K IC29c c29p9 ref33 c29c
R R415 v12 c29c 2.2k
K IC29d r152 c29c c2913
R R175 vcc c2913 4.7k
H c2913 42 1.3 1.5

R R215 q59a t11b 10k
R R215b t11b 0 10k
Q TR11 g1 t11b 0
R R216 v12 g1 10k
R R200 q59b t10b 10k
R R201 t10b 0 10k
Q TR10 g2 t10b 0
R R199 v12 g2 10k

.sub LEVEL snd con gate to r
C 1 snd mi 2.2u
M 1 mi con mo
C 2 mo w 2.2u
S 1 w b gate
R 1 v12 b 10k
R 2 b 0 10k
C 3 b n 2.2u
R 3 n to r
.end
U IC20 LEVEL snd1 con20 g1 fsum 10k
U IC19 LEVEL snd1 con19 g1 i40p6 51k
U IC34 LEVEL snd2 con34 g2 fsum 10k
U IC33 LEVEL snd2 con33 g2 i40p6 51k
R R426 front fsum 33k
A IC32b v6 fsum front 0.02 10.5
C C15 front n15 2.2u
R R409 n15 sum 82k

*******************************************************************************
* D-5: melody for a high score. Vibrato, two oscillators with three notes
*******************************************************************************
R R13 v12 n13 15k
R R12 n13 0 47k
R R14 n13 i1m2 100k
R R15 n13 i1p3 51k
R R16 i1p3 0 51k
C C3 i1m2 lfo 0.47u
A IC1a i1p3 i1m2 lfo 0.02 10.5
R R5 i1m2 c1 51k
R R17 v6 i1p5 100k
R R19 i1p5 o1_7 180k
X IC1b i1p5 lfo o1_7 0.02 10.5
R R18 o1_7 n18b 10k
D D1 n18b b1
R R11 b1 0 2.2k
Q TR1 c1 b1 0
R R20 v12 ref 33k
R R10 ref 0 10k

O na_o 20
O nb_o 21
O nc_o 22
R R23 v12 comu 1k
R VR4 comu na_o 339
R VR5 comu nb_o 674    * with R41
R VR6 comu nc_o 1295   * with R45
R R4 comu i1m9 39k
R R9 i1m9 cvu 10k
C C2 lfo n2 4.7u
R R8 n2 i1m9 1M
A IC1c ref i1m9 cvu 0.02 10.5
O na_l 20
O nb_l 21
O nc_l 22
R R1 v12 coml 1k
R VR1 coml na_l 339
R VR2 coml nb_l 674    * with R2
R VR3 coml nc_l 1295   * with R21
R R3 coml i1m13 39k
R R6 i1m13 cvl 10k
C C1 lfo n1 4.7u
R R7 n1 i1m13 1M
A IC1d ref i1m13 cvl 0.02 10.5

.sub SAWTOOTH cv out
R 1 cv m 51k
R 2 cv p 51k
R 3 p 0 51k
C 1 m out 0.022u
A 1 p m out 1.5 10.5
R 4 o sp 100k
R 5 sp v6 47k
X 2 sp out o 1.5 10.5
R 6 o d 10k
D 1 d b
R 7 b 0 2.2k
Q 1 c b 0
R 8 m c 560
.end
U IC2 SAWTOOTH cvu sawu
U IC3 SAWTOOTH cvl sawl

R R31 sawu i15m 100k
R R39 sawl i15m 220k
R R115 i15m mix 100k
A IC15c v6 i15m mix 0.02 10.5
R R43 mix n43 4.7k
R R46 n43 i6p10 4.7k
C C13 n43 lp 0.033u
C C12 i6p10 0 6800p
A IC6c i6p10 lp lp 0.02 10.5
C C11 lp n11 6800p
C C10 n11 i6p12 6800p
R R44 n11 hp 12k
R R42 i6p12 v6 22k
A IC6d i6p12 hp hp 0.02 10.5

I q123 24 0.2 3.4
D D4 q123 n49
R R49 n49 env 1.1k
C C14 env 0 6.8u
R R52 env 0 470k
O nh_o 23
R R55 env nh_o 68k
A IC6a env envf envf 0.02 10.5
R R50 vcc n47 2.7k
R R47 n47 0 5.1k
R R48 envf i6m6 33k
R R57 i6m6 con7 15k
A IC6b n47 i6m6 con7 0.02 10.5
C C8 hp n8 1u
M IC7 n8 con7 mco7
C C15b mco7 n15b 2.2u
R R408 n15b sum 39k

* clock of the melody
I ic27_11 25 0.25 3.4
R R114 ic27_11 ic27_12 1k
R R113 ic27_12 0 22k
C C106 ic27_12 0 29u
H ic27_12 43 0.8 1.6

*******************************************************************************
* D-4: mixer
*******************************************************************************
R R414 sum vm 22k
A IC66b v6 sum vm 0.02 10.5
C C103 vm n103 10u
R R413 n103 no 1k
R R406 no mute 100
O mute 12
R R407 no out 1k
R RAMP out 0 10k   * input of the amplifier
Y out
)";
