/*
 * ============================================
 *   Hello World - UNIHIKER K10
 *   Board  : UNIHIKER K10 (DFRobot)
 *   Library: unihiker_k10.h
 * ============================================
 *  Board Manager URL:
 *  https://downloadcd.dfrobot.com.cn/UNIHIKER/package_unihiker_index.json
 * ============================================
 */

#include "unihiker_k10.h"

UNIHIKER_K10 k10;

void setup() {
  // Initialize the K10 hardware
  k10.begin();

  // Initialize the screen
  // Rotation: 0 = 0°, 1 = 90°, 2 = 180°, 3 = 270°
  k10.initScreen(2);

  // Create a drawing canvas
  k10.creatCanvas();

  // Set background color: white (0xFFFFFF)
  k10.setScreenBackground(0xFFFFFF);

  // Draw "Hello World" text
  // Correct API: canvasText(text, lineNumber, color)
  // lineNumber = which line to display on (1, 2, 3 ...)
  k10.canvas->canvasText("Hello World", 5, 0x000000);

  // Push the canvas to the physical screen
  k10.canvas->updateCanvas();
}

void loop() {
  // Nothing required for a static display
}
