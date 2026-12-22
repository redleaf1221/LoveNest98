#ifndef STORY_VM_H
#define STORY_VM_H

/* Read the system date once (call before title/story loop). */
void story_vm_init(void);

/* Play the first-playthrough script until its OP_END. */
void story_vm_run(void);

#endif /* STORY_VM_H */
