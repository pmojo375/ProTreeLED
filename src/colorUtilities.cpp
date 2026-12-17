#include "ledFunctions.h"

// Function to convert a CRGB value to a hex color string
String CRGBToHex(const CRGB& color) {
    char hexColor[8]; // Buffer to hold the resulting hex string

    sprintf(hexColor, "#%02X%02X%02X", color.r, color.g, color.b);
    return String(hexColor);
}

void setAll(CRGB color) {
    for(int i = 0; i < NUM_LEDS; i++) {
        leds[i] = color;
    }
    FastLED.show();
}

void fadeToBlack(int ledNo, byte fadeValue) {
    leds[ledNo].fadeToBlackBy(fadeValue);
}

// Function to convert a single hexadecimal character to an integer
uint8_t hexCharToUint(char hexChar)
{
  if (hexChar >= '0' && hexChar <= '9')
  {
    return hexChar - '0';
  }
  else if (hexChar >= 'A' && hexChar <= 'F')
  {
    return 10 + (hexChar - 'A');
  }
  else if (hexChar >= 'a' && hexChar <= 'f')
  {
    return 10 + (hexChar - 'a');
  }
  else
  {
    return 0;
  }
}

// Function to convert a two-character hexadecimal string to an unsigned byte (uint8_t)
uint8_t hexStringToUint8(String hexString)
{
  return 16 * hexCharToUint(hexString.charAt(0)) + hexCharToUint(hexString.charAt(1));
}

// Function to convert a hex color string to a CRGB object
CRGB hexToCRGB(String hexColor)
{
  if (hexColor.length() < 6)
  {
    // Return black or some default color if the string is too short
    return CRGB::Black;
  }

  uint8_t r = hexStringToUint8(hexColor.substring(1, 3));
  uint8_t g = hexStringToUint8(hexColor.substring(3, 5));
  uint8_t b = hexStringToUint8(hexColor.substring(5, 7));

  return CRGB(r, g, b);
}
