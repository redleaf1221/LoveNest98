#ifndef SCENE_H
#define SCENE_H

/*
 * A scene is a self-contained chunk of the game flow.  enter() prepares its
 * screen/palette, run() advances it (usually until an input or fade ends),
 * and leave() cleans up anything that must not leak into the next scene.
 */
typedef struct Scene {
    const char *name;
    void (*enter)(void);
    void (*run)(void);
    void (*leave)(void);
} Scene;

void scene_run(const Scene *scene);

#endif /* SCENE_H */
