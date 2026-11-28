/* pvz_button_icons.h -- generated from ps-buttons.png: where each
 * button is in resources/buttons/icons.png. The character of button i is
 * U+E000 + i. */
#define PVZ_ICON_H 96
#define PVZ_ICON_COUNT 13
enum {
  PVZ_ICON_A,
  PVZ_ICON_B,
  PVZ_ICON_X,
  PVZ_ICON_Y,
  PVZ_ICON_PLUS,
  PVZ_ICON_MINUS,
  PVZ_ICON_L,
  PVZ_ICON_R,
  PVZ_ICON_ZL,
  PVZ_ICON_ZR,
  PVZ_ICON_LSTICK,
  PVZ_ICON_RSTICK,
  PVZ_ICON_DPAD,
};
static const struct {
  int x, w;
} k_pvz_icons[PVZ_ICON_COUNT] = {
    {0, 93}, /* A */
    {93, 93}, /* B */
    {186, 95}, /* X */
    {281, 93}, /* Y */
    {374, 95}, /* PLUS */
    {469, 95}, /* MINUS */
    {564, 116}, /* L */
    {680, 116}, /* R */
    {796, 134}, /* ZL */
    {930, 134}, /* ZR */
    {1064, 95}, /* LSTICK */
    {1159, 95}, /* RSTICK */
    {1254, 95}, /* DPAD */
};
