#include "GlyphTable.h"
#include "Helpers.h"
#include "TTFHeader.h"
#include "cdt/draw.h"
#include "cdt/contour.h"
#include "cdt/constrain.h"
#include "cdt/geometry.h"
#include <algorithm>
#include <vector>
#include <tuple>
#include <iostream>
#include <bitset>
#include <cmath>
#include <unordered_map>
#include <unordered_set>
using namespace std;

Glyph::Glyph(
    int16_t numberOfContours, // NOLINT(bugprone-easily-swappable-parameters)
    vector<int> windingDirections,
    FWord xMin,
    FWord yMin, // NOLINT(bugprone-easily-swappable-parameters)
    FWord xMax,
    FWord yMax,
    vector<uint16_t> endPtsOfContours,
    uint16_t instructionLength,
    vector<uint8_t> instructions,
    vector<uint8_t> flags,
    vector<int16_t> xCoordinates,
    vector<int16_t> yCoordinates,
    UFWord advanceWidth,
    FWord leftSideBearing
) : numberOfContours(numberOfContours),
    windingDirections(windingDirections),
    xMin(xMin),
    yMin(yMin),
    xMax(xMax),
    yMax(yMax),
    endPtsOfContours(std::move(endPtsOfContours)),
    instructionLength(instructionLength),
    instructions(std::move(instructions)),
    flags(std::move(flags)),
    xCoordinates(std::move(xCoordinates)),
    yCoordinates(std::move(yCoordinates)),
    advanceWidth(advanceWidth),
    leftSideBearing(leftSideBearing) {}

int16_t Glyph::getNumberOfContours() const { return numberOfContours; }
const vector<int>& Glyph::getWindingDirections() const { return windingDirections; }
FWord Glyph::getXMin() const { return xMin; }
FWord Glyph::getYMin() const { return yMin; }
FWord Glyph::getXMax() const { return xMax; }
FWord Glyph::getYMax() const { return yMax; }
const vector<uint16_t>& Glyph::getEndPtsOfContours() const { return endPtsOfContours; }
uint16_t Glyph::getInstructionLength() const { return instructionLength; }
const vector<uint8_t>& Glyph::getInstructions() const { return instructions; }
const vector<uint8_t>& Glyph::getFlags() const { return flags; }
const vector<int16_t>& Glyph::getXCoordinates() const { return xCoordinates; }
const vector<int16_t>& Glyph::getYCoordinates() const { return yCoordinates; }
uint16_t Glyph::getAdvanceWidth() const { return advanceWidth; }
int16_t Glyph::getLeftSideBearing() const { return leftSideBearing; }

void Glyph::setAdvanceWidth(uint16_t width) {
    advanceWidth = width;
}

void Glyph::setLeftSideBearing(int16_t lsb) {
    leftSideBearing = lsb;
}

Glyph Glyph::parseSimpleGlyph(const vector<char>& data, uint32_t offset, int16_t numberOfContours, int16_t xMin, int16_t yMin, int16_t xMax, int16_t yMax) { // NOLINT(bugprone-easily-swappable-parameters)
    int pos = static_cast<int>(offset);

    vector<uint16_t> endPtsOfContours;
    endPtsOfContours.reserve(numberOfContours);
    for (int i = 0; i < numberOfContours; ++i) { endPtsOfContours.push_back(read2Bytes(data, pos)); }

    uint16_t instructionLength = read2Bytes(data, pos);
    vector<uint8_t> instructions;
    instructions.reserve(instructionLength);
    for (int i = 0; i < instructionLength; ++i) { instructions.push_back(readByte(data, pos)); }

    vector<uint8_t> flags;
    uint16_t totalPoints = endPtsOfContours.back() + 1;
    for (int i = 0; i < totalPoints; ++i) {
        uint8_t flag = data[pos++];
        flags.push_back(flag);
        if ((flag & 8) != 0) { // Repeat flag
            uint8_t repeatCount = data[pos++];
            for (int j = 0; j < repeatCount; ++j) {
                flags.push_back(flag);
                ++i;
            }
        }
    }

    vector<int16_t> xCoordinates;
    int16_t currentX = 0;
    for (int i = 0; i < totalPoints; ++i) {
        if ((flags[i] & 2) != 0) { // Short vector
            auto delta = static_cast<uint8_t>(data[pos++]);
            if (!((flags[i] & 16) != 0)) { // Short vector with negative values
                currentX = static_cast<int16_t>(currentX - delta);
            } else { // Short vector with positive values
                currentX = static_cast<int16_t>(currentX + delta);
            }
        } else if (!((flags[i] & 16) != 0)) { // Long vector
            currentX = static_cast<int16_t>(currentX + readS16(data, pos));
        }
        xCoordinates.push_back(currentX);
    }

    vector<int16_t> yCoordinates;
    int16_t currentY = 0;
    for (int i = 0; i < totalPoints; ++i) {
        if ((flags[i] & 4) != 0) { // Short vector
            auto delta = static_cast<uint8_t>(data[pos++]);
            if ((flags[i] & 32) != 0) { // Short vector with positive values
                currentY = static_cast<int16_t>(currentY + delta);
            } else { // Short vector with negative values
                currentY = static_cast<int16_t>(currentY - delta);
            }
        } else if (!((flags[i] & 32) != 0)) { // Long vector
            currentY = static_cast<int16_t>(currentY + readS16(data, pos));
        }
        yCoordinates.push_back(currentY);
    }

    vector<int> windingDirections = calculateWindingDirections(endPtsOfContours, xCoordinates, yCoordinates);

    return {numberOfContours, windingDirections, xMin, yMin, xMax, yMax, endPtsOfContours, instructionLength, instructions, flags, xCoordinates, yCoordinates, 0, 0};
}

Glyph Glyph::parseCompoundGlyph(const vector<char>& data, const vector<uint32_t>& locas, uint32_t glyfTableBase, uint32_t componentDataStart, int16_t xMin, int16_t yMin, int16_t xMax, int16_t yMax) { // NOLINT(bugprone-easily-swappable-parameters, readability-function-cognitive-complexity)
    struct ComponentData { // NOLINT(readability-identifier-length)
        uint16_t glyphIndex;
        float a, b, c, d;
        int16_t dx, dy;
    };

    int pos = static_cast<int>(componentDataStart);
    bool keepGoing = true;
    vector<ComponentData> components;

    while (keepGoing) {
        uint16_t flag = read2Bytes(data, pos);
        bool isWord = (flag & 1) != 0;
        bool isXY = (flag >> 1 & 1) != 0;
        bool moreGlyphs = (flag >> 5 & 1) != 0;
        if (!moreGlyphs) {
            keepGoing = false;
        }
        bool weHaveScale = (flag >> 3 & 1) != 0;
        bool weHaveXYScale = (flag >> 6 & 1) != 0;
        bool weHaveTwoByTwo = (flag >> 7 & 1) != 0;

        ComponentData comp{};
        comp.glyphIndex = read2Bytes(data, pos);

        if (isWord) {
            if (isXY) {
                // Signed 16-bit xy offsets
                comp.dx = readS16(data, pos);
                comp.dy = readS16(data, pos);
            } else {
                // Unsigned 16-bit point indices — anchor matching not implemented; consume and zero
                read2Bytes(data, pos);
                read2Bytes(data, pos);
                comp.dx = 0;
                comp.dy = 0;
            }
        } else {
            if (isXY) {
                // Signed 8-bit xy offsets — cast via int8_t to sign-extend
                comp.dx = static_cast<int16_t>(static_cast<int8_t>(readByte(data, pos)));
                comp.dy = static_cast<int16_t>(static_cast<int8_t>(readByte(data, pos)));
            } else {
                // Unsigned 8-bit point indices — anchor matching not implemented; consume and zero
                readByte(data, pos);
                readByte(data, pos);
                comp.dx = 0;
                comp.dy = 0;
            }
        }

        comp.a = 1.0F;
        comp.b = 0.0F;
        comp.c = 0.0F;
        comp.d = 1.0F;

        if (weHaveScale) {
            auto scale = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
            comp.a = scale;
            comp.d = scale;
        } else if (weHaveXYScale) {
            comp.a = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
            comp.d = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
        } else if (weHaveTwoByTwo) {
            comp.a = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
            comp.b = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
            comp.c = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
            comp.d = static_cast<float>(static_cast<int16_t>(read2Bytes(data, pos))) / 16384.0F;
        }

        components.push_back(comp);
    }

    int16_t numberOfContours = 0;
    vector<uint16_t> endPtsOfContours;
    uint16_t instructionLength = 0;
    vector<uint8_t> instructions;
    vector<uint8_t> flags;
    vector<int16_t> xCoordinatesPush;
    vector<int16_t> yCoordinatesPush;
    for (size_t i = 0; i < components.size(); ++i) {
        const ComponentData& comp = components[i];
        size_t pointOffset = xCoordinatesPush.size();
        Glyph glyph = Glyph::parseGlyph(data, locas, glyfTableBase, glyfTableBase + locas[comp.glyphIndex]);
        numberOfContours = static_cast<int16_t>(glyph.getNumberOfContours() + numberOfContours);
        for (uint16_t endPt : glyph.getEndPtsOfContours()) {
            endPtsOfContours.push_back(static_cast<uint16_t>(endPt + pointOffset));
        }
        for (uint8_t f : glyph.getFlags()) {
            flags.push_back(f);
        }
        instructionLength += glyph.getInstructionLength();
        for (uint8_t instr : glyph.getInstructions()) {
            instructions.push_back(instr);
        }
        const vector<int16_t>& xCoords = glyph.getXCoordinates();
        const vector<int16_t>& yCoords = glyph.getYCoordinates();
        for (size_t j = 0; j < xCoords.size(); ++j) {
            float xPrime = (comp.a * static_cast<float>(xCoords[j])) + (comp.c * static_cast<float>(yCoords[j])) + static_cast<float>(comp.dx);
            float yPrime = (comp.b * static_cast<float>(xCoords[j])) + (comp.d * static_cast<float>(yCoords[j])) + static_cast<float>(comp.dy);
            xCoordinatesPush.push_back(static_cast<int16_t>(std::round(xPrime)));
            yCoordinatesPush.push_back(static_cast<int16_t>(std::round(yPrime)));
        }
    }

    vector<int> windingDirections = calculateWindingDirections(endPtsOfContours, xCoordinatesPush, yCoordinatesPush);

    return {numberOfContours, windingDirections, xMin, yMin, xMax, yMax, endPtsOfContours, instructionLength, instructions, flags, xCoordinatesPush, yCoordinatesPush, 0, 0};
}


Glyph Glyph::parseGlyph(const vector<char>& data, const vector<uint32_t>& locas, uint32_t glyfTableBase, uint32_t offset) { // NOLINT(bugprone-easily-swappable-parameters)
    int pos = static_cast<int>(offset);
    auto numberOfContours = static_cast<int16_t>(read2Bytes(data, pos));
    auto xMin = static_cast<int16_t>(read2Bytes(data, pos));
    auto yMin = static_cast<int16_t>(read2Bytes(data, pos));
    auto xMax = static_cast<int16_t>(read2Bytes(data, pos));
    auto yMax = static_cast<int16_t>(read2Bytes(data, pos));

    if (numberOfContours >= 0) {
        return Glyph::parseSimpleGlyph(data, pos, numberOfContours, xMin, yMin, xMax, yMax);
    }

    return Glyph::parseCompoundGlyph(data, locas, glyfTableBase, pos, xMin, yMin, xMax, yMax);
}

void Glyph::addPointsBetween() {
    vector<int16_t> newXCoordinates;
    vector<int16_t> newYCoordinates;
    vector<uint8_t> newFlags;
    vector<uint16_t> newEndPtsOfContours;

    size_t n = xCoordinates.size(); // NOLINT(readability-identifier-length)
    size_t contourIndex = 0;
    size_t contourStartIndex = 0;

    for (size_t i = 0; i < n; ++i) {
        // Add the current point
        newXCoordinates.push_back(xCoordinates[i]);
        newYCoordinates.push_back(yCoordinates[i]);
        newFlags.push_back(flags[i]);

        // Check if the next point is part of the same contour or a new contour
        if (contourIndex < endPtsOfContours.size() && i == endPtsOfContours[contourIndex]) {
            // Handle wrap-around case for the end of the contour
            size_t firstPointIndex = contourStartIndex;
            size_t lastPointIndex = i;

            bool isLastPointOnCurve = (flags[lastPointIndex] & 1) != 0;
            bool isFirstPointOnCurve = (flags[firstPointIndex] & 1) != 0;

            if (!isLastPointOnCurve && !isFirstPointOnCurve) {
                // Add an on-curve point between two off-curve points
                auto midX = static_cast<int16_t>((xCoordinates[lastPointIndex] + xCoordinates[firstPointIndex]) / 2);
                auto midY = static_cast<int16_t>((yCoordinates[lastPointIndex] + yCoordinates[firstPointIndex]) / 2);

                newXCoordinates.push_back(midX);
                newYCoordinates.push_back(midY);
                newFlags.push_back(1); // On-curve point
            }

            // Move to the next contour
            newEndPtsOfContours.push_back(newXCoordinates.size() - 1);
            contourIndex++;
            contourStartIndex = i + 1;
        } else {
            // Determine the index of the next point (wrap around within the same contour)
            size_t nextIndex = (i + 1) % n;

            if (contourIndex < endPtsOfContours.size() && nextIndex > endPtsOfContours[contourIndex]) {
                nextIndex = contourStartIndex;
            }

            // Determine if current and next points are on-curve or off-curve
            bool isCurrentOnCurve = (flags[i] & 1) != 0;
            bool isNextOnCurve = (flags[nextIndex] & 1) != 0;

            // Add points between current and next points
            if (!isCurrentOnCurve && !isNextOnCurve) {
                // Add an on-curve point between two off-curve points
                auto midX = static_cast<int16_t>((xCoordinates[i] + xCoordinates[nextIndex]) / 2);
                auto midY = static_cast<int16_t>((yCoordinates[i] + yCoordinates[nextIndex]) / 2);

                newXCoordinates.push_back(midX);
                newYCoordinates.push_back(midY);
                newFlags.push_back(1); // On-curve point
            }
        }
    }

    // Set updated values
    xCoordinates = newXCoordinates;
    yCoordinates = newYCoordinates;
    flags = newFlags;
    endPtsOfContours = newEndPtsOfContours;
}

void Glyph::printGlyph() {
    cout << "----------------------------------------------------------------------" << '\n';
    cout << "Number of contours: " << numberOfContours << '\n';
    cout << "xMin: " << xMin << ", yMin: " << yMin << ", xMax: " << xMax << "yMax: " << yMax << '\n';
    cout << "Instruction Length: " << instructionLength << '\n';

    cout << "Endpoints of contours: ";
    for (uint16_t endpt : endPtsOfContours) {
        cout << endpt << ", ";
    } cout << '\n';

    cout << "Endpoints of contours: ";
    for (uint8_t inst : instructions) {
        cout << static_cast<int>(inst) << ", ";
    } cout << '\n';

    for (size_t i = 0; i < xCoordinates.size(); i++) {
        cout << "Point " << i << " X: " << xCoordinates[i] << ", Y: " << yCoordinates[i] << ", Flags: " << bitset<8>(flags[i]) << '\n';
    }
}

const vector<Triangle>& Glyph::getTriangles() const { return triangles; }

namespace {

// Upper bound on overlap-driven curve splitting passes. Real overlaps
// (Ephesis-style thin strokes) clear in 1-2 passes at normal sizes and up to
// ~5 at tiny ones; what's left after that is a curve that genuinely crosses
// another part of the outline (overlapping contours), which no amount of
// splitting can fix.
const int MAX_SUBDIVISION_ROUNDS = 8;

// A glyph outline point in font units (Y-up), but not necessarily on the
// integer font-unit grid: splitting a curve creates points between grid
// positions. Kept unrounded so repeated splitting doesn't accumulate rounding
// error; only the final CDT input gets rounded to a pixel Vertex.
struct OutlinePoint {
    double x;
    double y;
};

OutlinePoint midpointOf(const OutlinePoint& p, const OutlinePoint& q) {
    return {(p.x + q.x) / 2.0, (p.y + q.y) / 2.0};
}

// One piece of a contour: a straight line start -> end, or a quadratic Bezier
// (start, control, end). Consecutive segments share an endpoint exactly
// (segment i's end is bit-identical to segment i+1's start), so both always
// round to the same pixel.
struct OutlineSegment {
    OutlinePoint start;
    OutlinePoint control;
    OutlinePoint end;
    bool isCurve;
};

using OutlineContour = vector<OutlineSegment>;

// An OutlineSegment rounded to the glyph-local pixel grid the CDT works in.
// isCurve is false for straight lines AND for curves that rounded flat
// (control point exactly collinear with both ends): a zero-area control
// triangle can never exist as a mesh triangle, and a flat curve is just a
// straight line anyway.
struct MeshSegment {
    Vertex start;
    Vertex control;
    Vertex end;
    bool isCurve;
};

using MeshContour = vector<MeshSegment>;

// Turns one contour's raw TrueType points into line/curve segments. Follows
// the TrueType rules directly -- an implied on-curve midpoint between two
// consecutive off-curve points, and a contour with no on-curve points at all
// -- so this doesn't depend on addPointsBetween() having run first.
OutlineContour buildOutlineContour(const vector<int16_t>& xs, const vector<int16_t>& ys, const vector<uint8_t>& flags,
                                   size_t first, size_t count) {
    OutlineContour segments;
    if (count == 0) {
        return segments;
    }

    auto pointAt = [&](size_t k) -> OutlinePoint {
        size_t idx = first + (k % count);
        return {static_cast<double>(xs[idx]), static_cast<double>(ys[idx])};
    };
    auto isOnCurve = [&](size_t k) -> bool { return (flags[first + (k % count)] & 1) != 0; };

    size_t firstOnCurve = count;
    for (size_t k = 0; k < count; ++k) {
        if (isOnCurve(k)) {
            firstOnCurve = k;
            break;
        }
    }

    // Start at the first on-curve point -- or, if there isn't one, at the
    // implied on-curve point between the last and first (off-curve) points.
    OutlinePoint contourStart{};
    size_t walkFrom = 0;
    size_t walkCount = count;
    if (firstOnCurve < count) {
        contourStart = pointAt(firstOnCurve);
        walkFrom = firstOnCurve + 1;
        walkCount = count - 1;
    } else {
        contourStart = midpointOf(pointAt(count - 1), pointAt(0));
    }

    OutlinePoint current = contourStart;
    OutlinePoint pendingControl{};
    bool hasPendingControl = false;
    // Every remaining point once, then one last step back to the start to
    // close the contour.
    for (size_t step = 0; step <= walkCount; ++step) {
        bool closing = step == walkCount;
        OutlinePoint point = closing ? contourStart : pointAt(walkFrom + step);

        if (closing || isOnCurve(walkFrom + step)) {
            segments.push_back({current, hasPendingControl ? pendingControl : OutlinePoint{}, point, hasPendingControl});
            current = point;
            hasPendingControl = false;
            continue;
        }

        if (hasPendingControl) {
            OutlinePoint implied = midpointOf(pendingControl, point);
            segments.push_back({current, pendingControl, implied, true});
            current = implied;
        }
        pendingControl = point;
        hasPendingControl = true;
    }

    return segments;
}

// Glyph-local pixel space: no xOffset/yOffset -- those depend on where the
// glyph lands in a rendered string, which parsing doesn't know.
MeshSegment roundSegment(const OutlineSegment& segment, const FontTransform& ftrans) {
    auto toVertex = [&](const OutlinePoint& point) -> Vertex {
        return {static_cast<int>(ftrans.toPixelsFractional(point.x)), ftrans.toScreenYFractional(point.y, 0)};
    };

    MeshSegment rounded{toVertex(segment.start), {}, toVertex(segment.end), false};
    if (segment.isCurve) {
        rounded.control = toVertex(segment.control);
        rounded.isCurve = orientation(rounded.start, rounded.control, rounded.end) != 0;
    }
    return rounded;
}

vector<MeshContour> roundOutline(const vector<OutlineContour>& outline, const FontTransform& ftrans) {
    vector<MeshContour> mesh(outline.size());
    for (size_t c = 0; c < outline.size(); ++c) {
        mesh[c].reserve(outline[c].size());
        for (const OutlineSegment& segment : outline[c]) {
            mesh[c].push_back(roundSegment(segment, ftrans));
        }
    }
    return mesh;
}

// Whether two required mesh edges can coexist in one planar triangulation.
// Meeting at a shared endpoint is fine (that's every pair of neighbouring
// edges); crossing, touching mid-edge, or running along the same line out of
// a shared endpoint is not.
bool edgesConflict(const Vertex& a0, const Vertex& a1, const Vertex& b0, const Vertex& b1) {
    bool sharesA0 = a0 == b0 || a0 == b1;
    bool sharesA1 = a1 == b0 || a1 == b1;
    if (sharesA0 && sharesA1) {
        return false; // the same edge, required twice (e.g. both chords of a 2-point contour)
    }
    if (sharesA0 || sharesA1) {
        const Vertex& shared = sharesA0 ? a0 : a1;
        const Vertex& otherA = sharesA0 ? a1 : a0;
        const Vertex& otherB = (b0 == shared) ? b1 : b0;
        long long dot = static_cast<long long>(otherA.x - shared.x) * (otherB.x - shared.x) +
                        static_cast<long long>(otherA.y - shared.y) * (otherB.y - shared.y);
        return orientation(shared, otherA, otherB) == 0 && dot > 0;
    }
    return segmentsIntersect(a0, a1, b0, b1);
}

bool strictlyInsideTriangle(const Vertex& a, const Vertex& b, const Vertex& c, const Vertex& p) {
    auto sign = [](long long value) { return (value > 0) - (value < 0); };
    int s0 = sign(orientation(a, b, p));
    int s1 = sign(orientation(b, c, p));
    int s2 = sign(orientation(c, a, p));
    return s0 != 0 && s0 == s1 && s1 == s2;
}

// Curve rendering needs every curve's exact control triangle (start,
// control, end) to come out of the CDT as a mesh triangle, alongside every
// contour chord. That's only possible if none of those required edges cross.
// Script fonts break this constantly: hairline strokes plus long sweeping
// curves mean the chord of a curve on one side of a stroke sags straight
// through the control triangle of the curve on the other side (Ephesis 'D':
// a ~194px chord along the outside of the bowl cuts through the inner edge's
// control triangle). recoverConstraintEdge never flips away an
// already-recovered constraint, so one of the two then silently goes
// missing -- either that curve's wedge is never drawn, or a chord is lost and
// the inside/outside classification straddles the real boundary.
//
// Returns, per contour and segment, whether that segment is a curve whose
// control triangle can't coexist with the rest of the outline: one of its 3
// edges conflicts with another segment's edge, another vertex sits strictly
// inside it, or its control point lands exactly on another vertex. Lines are
// never flagged -- they can't be split into anything closer to the outline.
vector<vector<bool>> findConflictingCurves(const vector<MeshContour>& mesh) {
    struct OwnedEdge {
        Vertex v0;
        Vertex v1;
        size_t contour;
        size_t segment;
        int minX;
        int maxX;
        int minY;
        int maxY;
    };

    vector<OwnedEdge> edges;
    unordered_set<Vertex, VertexHash> onCurvePoints;
    unordered_map<Vertex, int, VertexHash> controlPointUses;

    auto addEdge = [&](const Vertex& v0, const Vertex& v1, size_t contour, size_t segment) {
        edges.push_back({v0, v1, contour, segment, min(v0.x, v1.x), max(v0.x, v1.x), min(v0.y, v1.y), max(v0.y, v1.y)});
    };

    vector<vector<bool>> conflicted(mesh.size());
    for (size_t c = 0; c < mesh.size(); ++c) {
        conflicted[c].assign(mesh[c].size(), false);
        for (size_t s = 0; s < mesh[c].size(); ++s) {
            const MeshSegment& segment = mesh[c][s];
            if (segment.start == segment.end) {
                continue; // rounded down to nothing at this size
            }
            onCurvePoints.insert(segment.start);
            addEdge(segment.start, segment.end, c, s);
            if (segment.isCurve) {
                addEdge(segment.start, segment.control, c, s);
                addEdge(segment.control, segment.end, c, s);
                ++controlPointUses[segment.control];
            }
        }
    }

    auto flag = [&](size_t contour, size_t segment) {
        if (mesh[contour][segment].isCurve) {
            conflicted[contour][segment] = true;
        }
    };

    // Sweep over edges sorted by left x, so only edges whose x-ranges overlap
    // ever get compared.
    sort(edges.begin(), edges.end(), [](const OwnedEdge& lhs, const OwnedEdge& rhs) { return lhs.minX < rhs.minX; });
    for (size_t i = 0; i < edges.size(); ++i) {
        const OwnedEdge& a = edges[i];
        for (size_t j = i + 1; j < edges.size() && edges[j].minX <= a.maxX; ++j) {
            const OwnedEdge& b = edges[j];
            if (a.contour == b.contour && a.segment == b.segment) {
                continue;
            }
            if (b.maxY < a.minY || b.minY > a.maxY) {
                continue;
            }
            if (edgesConflict(a.v0, a.v1, b.v0, b.v1)) {
                flag(a.contour, a.segment);
                flag(b.contour, b.segment);
            }
        }
    }

    vector<Vertex> points(onCurvePoints.begin(), onCurvePoints.end());
    for (const auto& entry : controlPointUses) {
        if (onCurvePoints.count(entry.first) == 0) {
            points.push_back(entry.first);
        }
    }
    sort(points.begin(), points.end(), [](const Vertex& lhs, const Vertex& rhs) { return lhs.x < rhs.x; });

    for (size_t c = 0; c < mesh.size(); ++c) {
        for (size_t s = 0; s < mesh[c].size(); ++s) {
            const MeshSegment& segment = mesh[c][s];
            if (!segment.isCurve || conflicted[c][s]) {
                continue;
            }
            if (onCurvePoints.count(segment.control) != 0 || controlPointUses[segment.control] > 1) {
                conflicted[c][s] = true;
                continue;
            }

            int minX = min({segment.start.x, segment.control.x, segment.end.x});
            int maxX = max({segment.start.x, segment.control.x, segment.end.x});
            int minY = min({segment.start.y, segment.control.y, segment.end.y});
            int maxY = max({segment.start.y, segment.control.y, segment.end.y});
            auto it = lower_bound(points.begin(), points.end(), minX,
                                  [](const Vertex& point, int x) { return point.x < x; });
            for (; it != points.end() && it->x <= maxX; ++it) {
                if (it->y >= minY && it->y <= maxY &&
                    strictlyInsideTriangle(segment.start, segment.control, segment.end, *it)) {
                    conflicted[c][s] = true;
                    break;
                }
            }
        }
    }

    return conflicted;
}

// Splits every curve whose control triangle conflicts with the rest of the
// outline in half (de Casteljau at t = 0.5), re-checks at the new rounded
// positions, and repeats. Each half's control triangle hugs the curve far
// more tightly (its height is a quarter of the original's), so overlaps from
// thin strokes clear quickly, and only the curves actually involved get
// split. Returns the final outline, rounded for the CDT.
vector<MeshContour> refineOutline(vector<OutlineContour> outline, const FontTransform& ftrans) {
    for (int round = 0;; ++round) {
        vector<MeshContour> mesh = roundOutline(outline, ftrans);
        if (round == MAX_SUBDIVISION_ROUNDS) {
            return mesh;
        }

        vector<vector<bool>> conflicted = findConflictingCurves(mesh);
        bool splitAny = false;
        for (size_t c = 0; c < outline.size(); ++c) {
            OutlineContour refined;
            refined.reserve(outline[c].size());
            for (size_t s = 0; s < outline[c].size(); ++s) {
                const OutlineSegment& segment = outline[c][s];
                if (!conflicted[c][s]) {
                    refined.push_back(segment);
                    continue;
                }
                OutlinePoint startSide = midpointOf(segment.start, segment.control);
                OutlinePoint endSide = midpointOf(segment.control, segment.end);
                OutlinePoint middle = midpointOf(startSide, endSide); // the curve's own point at t = 0.5
                refined.push_back({segment.start, startSide, middle, true});
                refined.push_back({middle, endSide, segment.end, true});
                splitAny = true;
            }
            outline[c] = std::move(refined);
        }

        if (!splitAny) {
            return mesh;
        }
    }
}

} // namespace

void Glyph::triangulateGlyph(const FontTransform& ftrans) {
    // Shoelace winding sign, usable on a contour (N points) or a single
    // triangle (3 points) alike -- as long as both callers pass points in
    // the same coordinate space, the results are directly comparable. Using
    // one function for both matters: comparing a contour winding computed in
    // font-unit (y-up) space against a triangle winding computed in screen
    // (y-down) space would have opposite sign conventions for the same
    // real-world shape.
    auto windingSign = [](const std::vector<Vertex>& pts) -> int {
        long long area2 = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const Vertex& a = pts[i];
            const Vertex& b = pts[(i + 1) % pts.size()];
            area2 += static_cast<long long>(a.x) * b.y - static_cast<long long>(b.x) * a.y;
        }
        return area2 < 0 ? 1 : 0; // 1 = clockwise, 0 = counter-clockwise (screen space)
    };

    vector<OutlineContour> outline;
    outline.reserve(endPtsOfContours.size());
    size_t contourStart = 0;
    for (uint16_t endpoint : endPtsOfContours) {
        if (endpoint >= xCoordinates.size()) {
            break; // malformed endPtsOfContours -- never index past the point arrays
        }
        size_t count = endpoint >= contourStart ? endpoint - contourStart + 1 : 0;
        outline.push_back(buildOutlineContour(xCoordinates, yCoordinates, flags, contourStart, count));
        contourStart = static_cast<size_t>(endpoint) + 1;
    }

    // Rounded to glyph-local pixels, with any curve whose control triangle
    // overlaps the rest of the outline already split (see refineOutline).
    vector<MeshContour> mesh = refineOutline(std::move(outline), ftrans);

    vector<Contour> contours;
    contours.reserve(mesh.size());
    vector<Vertex> extraVertices;        // off-curve control points, inserted alongside the contours
    vector<Edge> extraConstraints;       // each curve's two legs: on-curve -> control -> on-curve
    vector<Triangle> expectedCurveTriangles; // the exact (on, control, on) triangle for each curve segment

    for (const MeshContour& meshContour : mesh) {
        Contour contour;
        for (const MeshSegment& segment : meshContour) {
            // Distinct font points can round onto the same pixel at small
            // sizes (Astloch-Regular's 'A' at size 400). A zero-length piece
            // contributes nothing, so drop it; any other repeated point (a
            // contour pinching through one of its own points, two contours
            // touching) is fine to list twice -- triangulateConstrained only
            // ever inserts each distinct point once.
            if (segment.start == segment.end) {
                continue;
            }
            contour.push_back(segment.start);

            // A curve's chord (start -> end) is already a constraint via
            // `contour`; add the two legs through the control point too, so
            // the whole control triangle is forced intact.
            if (segment.isCurve) {
                extraVertices.push_back(segment.control);
                extraConstraints.push_back({segment.start, segment.control});
                extraConstraints.push_back({segment.control, segment.end});
                expectedCurveTriangles.push_back({segment.start, segment.control, segment.end});
            }
        }
        if (!contour.empty()) {
            contours.push_back(contour);
        }
    }

    triangles = triangulateConstrained(contours, extraVertices, extraConstraints, expectedCurveTriangles);

    auto sameVertexSet = [](const Triangle& a, const Triangle& b) -> bool {
        Vertex av[3] = {a.v0, a.v1, a.v2};
        Vertex bv[3] = {b.v0, b.v1, b.v2};
        bool used[3] = {false, false, false};
        for (const Vertex& vertex : av) {
            bool found = false;
            for (int j = 0; j < 3; ++j) {
                if (!used[j] && vertex == bv[j]) {
                    used[j] = true;
                    found = true;
                    break;
                }
            }
            if (!found) {
                return false;
            }
        }
        return true;
    };

    // Each triangle's position on the glyph: 0 = ordinary solid fill, 1 =
    // curve wedge using the direct Loop-Blinn test, 2 = curve wedge using
    // the flipped test. This is an ABSOLUTE per-wedge decision based on the
    // wedge's own (onCurve, control, onCurve) screen-space winding -- not
    // compared against its contour's winding. A fixed per-contour flip
    // (hole vs. outer) fixed holes but broke single-contour glyphs with
    // real local concave/convex variation within the same contour (e.g.
    // 'f''s hook curls the opposite way from the rest of its one contour).
    // Comparing each wedge's own absolute orientation to a fixed threshold
    // handles both: it was already equivalent to the per-contour rule for
    // any contour whose own winding happens to be 0 (that's why fixing
    // outer contours never needed revisiting), and naturally varies
    // per-wedge within a single contour where the old per-contour rule
    // couldn't.
    for (const Triangle& triangle : triangles) {
        size_t matchedIndex = expectedCurveTriangles.size();
        for (size_t ci = 0; ci < expectedCurveTriangles.size(); ++ci) {
            if (sameVertexSet(triangle, expectedCurveTriangles[ci])) {
                matchedIndex = ci;
                break;
            }
        }

        if (matchedIndex < expectedCurveTriangles.size()) {
            const Triangle& expected = expectedCurveTriangles[matchedIndex];
            int triangleWinding = windingSign({expected.v0, expected.v1, expected.v2});
            trianglePositions.push_back(triangleWinding == 0 ? 1 : 2);
            // expectedCurveTriangles[matchedIndex] was built as (onCurve,
            // control, onCurve), but sameVertexSet matches regardless of
            // order, so `triangle`'s own v0/v1/v2 may have the control point
            // at any position -- record which vertex it actually is.
            curveControlPoints.push_back(expected.v1);
        } else {
            trianglePositions.push_back(0);
            curveControlPoints.push_back({});
        }
    }

}

const vector<int>& Glyph::getTrianglePositions() const { return trianglePositions; }
const vector<Vertex>& Glyph::getCurveControlPoints() const { return curveControlPoints; }
