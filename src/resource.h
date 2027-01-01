// Shared resource IDs for the .rc file and the C++ source.
//
// These MUST be numeric and visible to BOTH: an identifier the resource
// compiler has never seen becomes a string-named resource, and
// LoadImage(MAKEINTRESOURCE(101)) then finds nothing.
#pragma once
#define IDI_APPICON 101

// the game picker's icons and the loading screen's art, per game (PNG / JPEG
// bytes as RCDATA, decoded by the tool's own readers)
#define IDR_ICON_ODC 301
#define IDR_SPLASH_ODC 321
#define IDR_ICON_A4HD 302
#define IDR_SPLASH_A4HD 322
#define IDR_ICON_GTR 303
#define IDR_SPLASH_GTR 323
#define IDR_ICON_GTR2 304
#define IDR_SPLASH_GTR2 324
#define IDR_ICON_AOD 305
#define IDR_SPLASH_AOD 325
#define IDR_ICON_A5HD 306
#define IDR_SPLASH_A5HD 326
#define IDR_ICON_ASS 307
#define IDR_SPLASH_ASS 327
#define IDR_ICON_A6HD 308
#define IDR_SPLASH_A6HD 328
#define IDR_ICON_A7 309
#define IDR_SPLASH_A7 329
#define IDR_ICON_AX 310
#define IDR_SPLASH_AX 330
#define IDR_ICON_A9 311
#define IDR_SPLASH_A9 331
#define IDR_ICON_A8 312
#define IDR_SPLASH_A8 332
#define IDR_ICON_UGT2 313
#define IDR_SPLASH_UGT2 333
#define IDR_ICON_FGT 314
#define IDR_SPLASH_FGT 334
#define IDR_ICON_INJ 315
#define IDR_SPLASH_INJ 335
#define IDR_ICON_UGT 317
#define IDR_SPLASH_UGT 337

#define IDR_APPICON_BIG 340
#define IDR_TREEICONS 341
#define IDR_TOOLBARICONS 342
#define IDR_UIICONS20 343
#define IDR_UIICONS32 344
