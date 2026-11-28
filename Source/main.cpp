// main.cpp: entry point. All lifecycle logic lives in Gfx::Application.

#include "Core/Application.h"
#include "Demo/DemoScene.h"

#include <memory>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    Gfx::Application app(std::make_unique<Gfx::DemoScene>());
    if (!app.Initialize())
        return 1;
    return app.Run();
}
