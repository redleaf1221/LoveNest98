#include "scene.h"

void scene_run(const Scene *scene)
{
    if (scene->enter) {
        scene->enter();
    }
    if (scene->run) {
        scene->run();
    }
    if (scene->leave) {
        scene->leave();
    }
}
