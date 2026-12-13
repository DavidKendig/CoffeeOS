// Every icon on the desktop, drawn in code on a 32x32 grid, plus the Java cup logo (the
// official vector artwork, carried as SVG path data).
#pragma once

#include "kit/graphics.h"

#include <optional>

namespace kit::icons {

inline constexpr Color STEEL{0x6B7C94}, STEEL_DARK{0x3D4A5C}, GREEN{0x3E8E41}, RED{0xC0392B}, BLUE{0x2E5C94};

Icon folder(int size);
Icon folderOpen(int size);
Icon document(int size);
Icon textDocument(int size);
Icon spreadsheet(int size);
Icon presentation(int size);
Icon pdf(int size);
Icon image(int size);
Icon terminal(int size);
Icon calculator(int size);
Icon computer(int size);
Icon trash(int size);
Icon paint(int size);
Icon settings(int size);
Icon monitor(int size);
Icon mine(int size);
Icon disk(int size);
Icon newDoc(int size);
Icon arrow(int size, int quarterTurns);  // 0 left, 1 up, 2 right, 3 down
Icon refresh(int size);
Icon glyph(int size, const std::string& letter, Color color, int style = BOLD, bool underlined = false);
Icon pencil(int size);
Icon lineTool(int size);
Icon rectangleTool(int size);
Icon ellipseTool(int size);
Icon fillTool(int size);
Icon eraser(int size);
Icon logo(int size);
Icon power(int size);
Icon lock(int size);
Icon info(int size);
Icon media(int size);
Icon mediaPlay(int size);
Icon mediaPause(int size);
Icon mediaStop(int size);
Icon mediaPrevious(int size);
Icon mediaNext(int size);
Icon mediaHandover(int size);
Icon network(int size);  // two machines and the wire between them
Icon install(int size);  // a disk with an arrow going in
Icon lion(int size);     // for Brave
Icon spark(int size);    // for Claude
Icon knot(int size);     // for ChatGPT

}  // namespace kit::icons

namespace kit::logo {

double width(double size);  // the artwork is taller than it is wide: size is the full grid
double height(double size);
// Draws the cup on its full grid, with its top left corner at (x, y).
void paint(Graphics& g, double x, double y, double size, std::optional<Color> tint = {}, double opacity = 1);
// Draws the cup with its own bounding box at (x, y).
void paintAt(Graphics& g, double x, double y, double size, std::optional<Color> tint = {}, double opacity = 1);

}  // namespace kit::logo
