#pragma once

#include <SDL.h>
#include "util.h"

void OpenGLRenderer_Create(struct RendererFuncs *funcs, bool use_opengl_es);
bool OpenGLRenderer_RecreateContext(void);
bool OpenGLRenderer_RecoverLostContext(SDL_Window *window, bool replaced_by_sdl);
bool OpenGLRenderer_ContextIsCurrent(SDL_Window *window);
bool OpenGLRenderer_ContextLost(void);
bool OpenGLRenderer_BeforePreview(void);
bool OpenGLRenderer_PreviewError(void);

#ifdef __ANDROID__
void OpenGLRenderer_ResumePresentation(void);
struct Hd2dScene;
void OpenGLRenderer_SetDiagnosticScene(const struct Hd2dScene *scene);
bool OpenGLRenderer_DiagnosticRendered(void);
#endif
