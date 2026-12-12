#pragma once

// WHAT THE MAIN THREAD LAST TOLD THE GL, answered without asking it
// (editor-performance.md M6). Code that draws saves a binding, a viewport or
// a switch with a glGet and puts it back after, and looks a uniform's
// location up every frame. Each such question goes to the driver, and with
// NVIDIA's threaded optimization on, the driver answers only once its own
// thread has carried out everything queued before it: a frame of an empty
// scene asked 171 of them and spent 1.15 of its 1.32 ms waiting.
//
// So the shadow sits in glad's table, the one every image of the process
// calls the GL through (the runtime compiles glad.c and no one else does).
// The calls that set what it keeps (glBindFramebuffer, glViewport, glEnable,
// glUseProgram, glBindTexture...) are passed on and remembered; the calls
// that ask (glGetIntegerv, glIsEnabled, glGetUniformLocation, a
// framebuffer's status...) are answered from what was remembered, and passed
// on only for what it does not know yet, which it then keeps. Nothing is
// assumed: a value is known only once it was set or asked, and a deletion
// that the GL itself turns into an unbinding unbinds here too.
//
// Only the thread that installed it, the main thread with the window's
// context current, is shadowed: the warm-up's threads (GLProgram) and their
// contexts of their own pass straight through.
//
// GHOST_GL_SHADOW=off passes every call through (each question still
// counted as a state read, FrameTiming's `stateReads`); GHOST_GL_SHADOW=check
// answers from the shadow and asks the driver as well, logging the first
// answers that differ.
namespace GLStateShadow
{
    // Puts the shadow in glad's table. Called once glad is loaded, on the main
    // thread, with the window's context current.
    void Install();

    // Forgets everything known, for the main thread's context changed under it.
    void Forget();
}
