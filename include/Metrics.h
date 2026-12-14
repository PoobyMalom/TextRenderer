#pragma once
#include <cstdint>
#include <vector>
#include "FontTypes.h"

struct HheaTable {
  Fixed version;
  FWord  ascent;
  FWord  descent;
  FWord  lineGap;
  UFWord advanceWidthMax;
  FWord  minLeftSideBearing;
  FWord  minRightSideBearing;
  FWord  xMaxExtent;
  int16_t  caretSlopeRise;
  int16_t  caretSlopeRun;
  FWord  caretOffset;
  int16_t  metricDataFormat;
  uint16_t numOfLongHorMetrics;

  static HheaTable parseHheaDirectory(const std::vector<char>& data, uint32_t hheaTableOffset);
};

struct longHorMetric {
  uint16_t advanceWidth;
  int16_t leftSideBearing;
};

class Metrics {
public:
  Metrics() : hheaTable{}, longHorMetrics{}, leftSideBearings{} {}

  const HheaTable& getHheaTable() const;
  const std::vector<longHorMetric>& getLongHorMetrics() const;
  const std::vector<int16_t>& getLeftSideBearings() const;
  // Metrics for one glyph. Glyphs past numOfLongHorMetrics share the last
  // advance width and take their lsb from leftSideBearings, per the hmtx spec.
  longHorMetric getGlyphMetric(uint32_t glyphIndex) const;

  void getMetrics(const std::vector<char>& data, uint32_t hheaTableOffset, uint32_t hmtxTableOffset, uint16_t numGlyphs);

private:
  HheaTable hheaTable;
  std::vector<longHorMetric> longHorMetrics;
  std::vector<int16_t> leftSideBearings;
};

// See docs/coordinates.md for the coordinate system conventions.
struct FontTransform {
  float pixelsPerEm;
  UFWord unitsPerEm;

  float toPixels(int16_t fontUnits) const {
    return fontUnits * pixelsPerEm / unitsPerEm;
  }

  // TTF is Y-up; screen/atlas is Y-down. baselineY is the pixel row of the baseline.
  int toScreenY(int16_t fontUnits, int baselineY) const {
    return baselineY - static_cast<int>(toPixels(fontUnits));
  }

  // Same as toPixels/toScreenY, for font-unit positions that fall between
  // the integer grid (e.g. points created by splitting a quadratic curve in
  // Glyph::triangulateGlyph). Deliberately the same float arithmetic as the
  // int16_t versions, so an integer-valued input rounds to exactly the same
  // pixel as it does everywhere else (outline drawing, etc.).
  float toPixelsFractional(double fontUnits) const {
    return static_cast<float>(fontUnits) * pixelsPerEm / unitsPerEm;
  }

  int toScreenYFractional(double fontUnits, int baselineY) const {
    return baselineY - static_cast<int>(toPixelsFractional(fontUnits));
  }
};
