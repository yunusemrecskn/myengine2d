#include "Runtime/Application.h"
#include "TestHarness.h"
#include <SDL2/SDL.h>
#include <cstdio>

class CloseCheck final : public Application {
public:
    explicit CloseCheck(bool consume,bool windowEvent):Application(config()),m_consume(consume),m_windowEvent(windowEvent) {}
    int updates=0,closeEvents=0;
    bool openAtShutdown=false;
    void onInit() override {
        m_useDefaultSceneRender=false;
        SDL_Event event{};
        if(m_windowEvent) {event.type=SDL_WINDOWEVENT;event.window.event=SDL_WINDOWEVENT_CLOSE;event.window.windowID=SDL_GetWindowID(getWindow().getSDLWindow());}
        else event.type=SDL_QUIT;
        SDL_PushEvent(&event);
    }
    bool onEvent(const SDL_Event& event) override {
        if(event.type==SDL_QUIT || (event.type==SDL_WINDOWEVENT && event.window.event==SDL_WINDOWEVENT_CLOSE)) {++closeEvents;return m_consume;}
        return false;
    }
    void onUpdate(float) override {if(++updates==2) quit();}
    void onShutdown() override {openAtShutdown=getWindow().isOpen();}
private:
    static AppConfig config() {AppConfig value;value.title="Runtime close request regression";value.width=320;value.height=240;return value;}
    bool m_consume,m_windowEvent;
};
class InitQuitCheck final : public Application {
public:
    int updates = 0;
    bool stopped = false;
    void onInit() override { m_useDefaultSceneRender = false; quit(); }
    void onUpdate(float) override { ++updates; quit(); }
    void onShutdown() override { stopped = true; }
};
int main() {
    const TestHarness::Init harness("Runtime window lifecycle");
    {
        InitQuitCheck app;
        app.run();
        if (app.updates != 0 || !app.stopped) {
            std::fprintf(stderr, "FAIL quit during initialization was ignored\n"); return 1;
        }
    }
    for(bool windowEvent:{false,true}) for(bool consume:{false,true}) {
        CloseCheck app(consume,windowEvent);app.run();
        if(app.closeEvents<1 || (consume?(app.updates!=2 || !app.openAtShutdown):(app.updates>1 || app.openAtShutdown))) {
            std::fprintf(stderr,"FAIL close event=%d consumed=%d updates=%d open=%d\n",windowEvent,consume,app.updates,app.openAtShutdown);return 1;
        }
    }
    std::puts("PASS SDL quit/window-close veto and subsequent frames / accepted close / engine restart");
}
