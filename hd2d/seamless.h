// The overworld as one map: no stop at the border of an area, and the camera always follows Link.
// The game still has only one area loaded. Its neighbours are looked up in the unpacked map, and when Link
// steps over a border the next area is loaded within that one step, while he and the camera just go on.
// It is a feature of the saved state (kFeatures0_SeamlessWorld), so replays keep behaving as they were recorded.
#ifndef HD2D_SEAMLESS_H_
#define HD2D_SEAMLESS_H_
#include "src/types.h"
#ifdef __cplusplus
extern "C" {
#endif

bool Seamless_On(void);                     // the common overworld, and the feature is on
bool Seamless_Outside(uint16 x, uint16 y);  // is this pixel of the overworld beyond the loaded area? Only if Seamless_On
uint16 Seamless_BlockAt(uint16 x, uint16 y);  // the 16x16 block there, in whatever area that is
// While the mirror is showing the outgoing map, its loaded blocks are
// still in RAM but the neighboring map world differs from the destination.
uint16 Seamless_BlockAtInWorld(uint16 x, uint16 y, int world);
int Seamless_AreaAt(int x, int y);          // the area at this pixel, without the bit of the dark world. -1: not on the map
const uint16 *Seamless_Map(int area);       // 64 x 64 blocks of an area that is not loaded, as Link would find it now

// Each step of the game, before and after Link has moved.
void Seamless_BeginStep(void);
bool Seamless_EndStep(void);                // true: the borders are taken care of
void Seamless_LeaveForClassic(void);        // accepted classic exit after direction and recoil checks
void Seamless_FollowLink(void);             // before the camera moves: brings it back to him, e.g. after he left a house near a border
void Seamless_Followers(void);              // once in each step: enemies that came with him and are too far turn back
bool Seamless_Away(int area, int home);    // this enemy is walking around or beaten: not to be set up a second time
void Seamless_MarkAway(int area);           // the same for the game, after it has loaded the list of this area
void Seamless_Forget(void);                 // other places: what was cut or killed in the areas around grows back

// For the 3D view: while this is on, Seamless_Map knows the loaded area as well.
void Seamless_ShowLoaded(bool on);
void Seamless_SetPreview(bool on);
bool Seamless_IsPreview(void);
void Seamless_RestoreActor(int k);
bool Seamless_IsFollowing(int k);
int Seamless_PlayerFeetY(void);
// Another area takes the place of the loaded one, only in g_ram. The caller puts that back.
void Seamless_Pretend(int area);
// For the camera: an area, and the ones around it that no way leads to, all as left, top, right, bottom.
typedef struct SeamlessView { int box[4], num_hidden, hidden[12][4]; } SeamlessView;
enum { kSeamlessBlend = 128, kSeamlessViews = 8 };  // this close to a border both sides of it count
int Seamless_Views(int x, int y, SeamlessView *views, int most);
void Seamless_LoadDrawings(int old);         // its tiles and colours. old: the area whose ones are loaded
const uint8 *Seamless_Loaded(int area);     // the sprites of an area that shall not come back yet, as bits, or NULL
extern bool g_seamless_wanted;              // explicit gameplay setting, recorded on logical steps

#ifdef __cplusplus
}
#endif
#endif
