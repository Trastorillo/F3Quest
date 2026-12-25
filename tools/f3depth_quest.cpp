// Prueba EGL sin ventana para Quest: dos capas, dos profundidades y lectura como en SpaceWarp.
#include <EGL/egl.h>
#include <cstdio>
#include "../android/eye_resolve.h"

static GLuint shader(GLenum kind, const char* text) {
    GLuint s = glCreateShader(kind);
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    return s;
}

int main() {
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLConfig cfg;
    EGLint n;
    EGLint attrs[] = {EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,
                      EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    EGLint size[] = {EGL_WIDTH,32,EGL_HEIGHT,32,EGL_NONE};
    EGLint api[] = {EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
    if (!eglInitialize(display,nullptr,nullptr) || !eglChooseConfig(display,attrs,&cfg,1,&n) || !n) return 2;
    EGLContext ctx = eglCreateContext(display,cfg,EGL_NO_CONTEXT,api);
    EGLSurface surface = eglCreatePbufferSurface(display,cfg,size);
    if (!eglMakeCurrent(display,surface,surface,ctx)) return 3;
    f3x::EyeResolve ms;
    if (!ms.init(1680,1760,GL_SRGB8_ALPHA8)) return 4;
    std::printf("MSAA real: %d muestras\n",ms.samples());
    GLuint tex[2], target;
    glGenTextures(2,tex);
    glGenFramebuffers(1,&target);
    for (int i=0;i<2;++i) {
        glBindTexture(GL_TEXTURE_2D_ARRAY,tex[i]);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,i ? GL_DEPTH_COMPONENT24 : GL_SRGB8_ALPHA8,1680,1760,2);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    }
    for (int eye=0;eye<2;++eye) {
        glBindFramebuffer(GL_FRAMEBUFFER,target);
        glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,tex[0],0,eye);
        glFramebufferTextureLayer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,tex[1],0,eye);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return 5;
        glViewport(252,264,1176,1232);
        ms.begin();
        glClearColor(eye,1-eye,0,1);
        glClearDepthf(eye ? 0.75f : 0.25f);
        glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
        GLenum err=ms.finish(target,true);
        if (err) { std::printf("resolve error %x\n",err); return 6; }
    }
    GLuint prog=glCreateProgram();
    glAttachShader(prog,shader(GL_VERTEX_SHADER,R"(#version 300 es
void main(){gl_Position=vec4((gl_VertexID==1)?3.0:-1.0,(gl_VertexID==2)?3.0:-1.0,0.0,1.0);})"));
    glAttachShader(prog,shader(GL_FRAGMENT_SHADER,R"(#version 300 es
precision highp float;
uniform highp sampler2DArray depthTex, colorTex;
out vec4 result;
void main(){
    ivec3 a=ivec3(840,880,0),b=ivec3(840,880,1);
    result=vec4(texelFetch(depthTex,a,0).r,texelFetch(depthTex,b,0).r,
                texelFetch(colorTex,a,0).g,texelFetch(colorTex,b,0).r);
})"));
    glLinkProgram(prog);
    glViewport(0,0,32,32);
    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog,"colorTex"),1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D_ARRAY,tex[0]);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY,tex[1]);
    glDrawArrays(GL_TRIANGLES,0,3);
    GLubyte p[4]={};
    glReadPixels(16,16,1,1,GL_RGBA,GL_UNSIGNED_BYTE,p);
    std::printf("profundidad %d %d, color %d %d (esperado 64 191 255 255)\n",p[0],p[1],p[2],p[3]);
    return glGetError() || p[0]<63 || p[0]>65 || p[1]<190 || p[1]>192 || p[2]!=255 || p[3]!=255;
}
