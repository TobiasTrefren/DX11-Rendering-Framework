// Objects.h: a small list of application-owned things to draw.
//
// Objects are plain data (no inheritance). Objects stores them in draw order
// and hands out stable ids. DrawObjects() renders them with the Draw API.
// Storage knows nothing about Direct2D, and Draw knows nothing about objects.

#pragma once

#include "Settings.h"

#include <cstdint>
#include <string>
#include <vector>

class Draw;

enum class ObjectType
{
    Line,            // (x, y) -> (x2, y2)
    Rect,            // x, y, width, height (outline)
    FilledRect,
    RoundedRect,     // + radius
    FilledRoundedRect,
    Circle,          // centre (x, y), radius (outline)
    FilledCircle,
    Triangle,        // (x, y), (x2, y2), (x3, y3)
    FilledTriangle,
    Text,            // text at (x, y) with font settings
    Image,           // image id at x, y, width, height
};

struct Object
{
    ObjectType type = ObjectType::FilledRect;
    float x = 0, y = 0, width = 0, height = 0;
    float x2 = 0, y2 = 0, x3 = 0, y3 = 0;
    float radius = 0;
    float thickness = 1;
    Color color;               // color.a is the opacity
    std::wstring text;
    std::wstring fontFamily;   // empty = default
    float fontSize = 0;        // 0 = default
    int fontWeight = 0;        // 0 = default
    int image = 0;             // id from Draw::LoadImage
    bool visible = true;
};

using ObjectId = std::uint32_t;

class Objects
{
public:
    ObjectId Add(const Object& object);
    // Returns nullptr if the id doesn't exist. Modify the object through the pointer.
    Object* Find(ObjectId id);
    const Object* Find(ObjectId id) const;
    bool Update(ObjectId id, const Object& object);
    bool Remove(ObjectId id);
    bool SetVisible(ObjectId id, bool visible);
    void Clear() { m_items.clear(); }
    std::size_t Count() const { return m_items.size(); }

    struct Entry
    {
        ObjectId id;
        Object object;
    };
    // In draw order (first added is drawn first).
    const std::vector<Entry>& All() const { return m_items; }

private:
    std::vector<Entry> m_items;
    ObjectId m_nextId = 1;
};

// Draws every visible object in order.
void DrawObjects(Draw& draw, const Objects& objects);
