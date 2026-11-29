#include "Objects.h"

#include "Draw.h"

#include <algorithm>

ObjectId Objects::Add(const Object& object)
{
    const ObjectId id = m_nextId++;
    m_items.push_back({ id, object });
    return id;
}

Object* Objects::Find(ObjectId id)
{
    // Linear search: object lists here are small, and order must be preserved.
    const auto it = std::find_if(m_items.begin(), m_items.end(), [id](const Entry& e) { return e.id == id; });
    return it != m_items.end() ? &it->object : nullptr;
}

const Object* Objects::Find(ObjectId id) const
{
    return const_cast<Objects*>(this)->Find(id);
}

bool Objects::Update(ObjectId id, const Object& object)
{
    Object* existing = Find(id);
    if (!existing)
        return false;
    *existing = object;
    return true;
}

bool Objects::Remove(ObjectId id)
{
    const auto it = std::find_if(m_items.begin(), m_items.end(), [id](const Entry& e) { return e.id == id; });
    if (it == m_items.end())
        return false;
    m_items.erase(it);
    return true;
}

bool Objects::SetVisible(ObjectId id, bool visible)
{
    Object* object = Find(id);
    if (!object)
        return false;
    object->visible = visible;
    return true;
}

void DrawObjects(Draw& draw, const Objects& objects)
{
    for (const Objects::Entry& entry : objects.All())
    {
        const Object& o = entry.object;
        if (!o.visible || o.color.a <= 0.0f)
            continue;
        switch (o.type)
        {
        case ObjectType::Line:              draw.Line(o.x, o.y, o.x2, o.y2, o.color, o.thickness); break;
        case ObjectType::Rect:              draw.Rect(o.x, o.y, o.width, o.height, o.color, o.thickness); break;
        case ObjectType::FilledRect:        draw.FillRect(o.x, o.y, o.width, o.height, o.color); break;
        case ObjectType::RoundedRect:       draw.RoundedRect(o.x, o.y, o.width, o.height, o.radius, o.color, o.thickness); break;
        case ObjectType::FilledRoundedRect: draw.FillRoundedRect(o.x, o.y, o.width, o.height, o.radius, o.color); break;
        case ObjectType::Circle:            draw.Circle(o.x, o.y, o.radius, o.color, o.thickness); break;
        case ObjectType::FilledCircle:      draw.FillCircle(o.x, o.y, o.radius, o.color); break;
        case ObjectType::Triangle:          draw.Triangle(o.x, o.y, o.x2, o.y2, o.x3, o.y3, o.color, o.thickness); break;
        case ObjectType::FilledTriangle:    draw.FillTriangle(o.x, o.y, o.x2, o.y2, o.x3, o.y3, o.color); break;
        case ObjectType::Text:
            draw.Text(o.text, o.x, o.y, o.color, TextStyle{ o.fontFamily, o.fontSize, o.fontWeight });
            break;
        case ObjectType::Image:             draw.Image(o.image, o.x, o.y, o.width, o.height, o.color.a); break;
        }
    }
}
