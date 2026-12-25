// Prueba EGL sin ventana para Quest: dos capas, dos profundidades y lectura como en SpaceWarp.
#include <EGL/egl.h>
#include <cstdio>
#include "../android/multiview_depth.h"

static GLuint shader(GLenum kind, const char* text) {
    GLuint s = glCreateShader(kind);
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    char log[1024]={}; glGetShaderInfoLog(s,1024,nullptr,log); if (*log) puts(log);return s;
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
    auto attach=(void(*)(GLenum,GLenum,GLuint,GLint,GLsizei,GLint,GLsizei))eglGetProcAddress("glFramebufferTextureMultisampleMultiviewOVR");
    if(!attach)return 4;
    GLuint tex[3], target;
    glGenTextures(1,tex);glGenTextures(1,tex+2);
    glGenFramebuffers(1,&target);glBindFramebuffer(GL_FRAMEBUFFER,target);
    GLenum formats[]={GL_SRGB8_ALPHA8,GL_R32F,GL_DEPTH_COMPONENT24};
    GLenum dest[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1,GL_DEPTH_ATTACHMENT};
    for (int i=0;i<3;++i) {
        if(i==1) continue;
        glBindTexture(GL_TEXTURE_2D_ARRAY,tex[i]);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY,1,formats[i],1680,1760,2);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D_ARRAY,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        attach(GL_FRAMEBUFFER,dest[i],tex[i],0,2,0,2);
        printf("attach %d %x\n",i,glGetError());
    }
    f3x::MultiviewDepth copy;
    if (!copy.init(1680,1760,attach)) return 5;
    tex[1]=copy.texture();
    glBindTexture(GL_TEXTURE_2D_ARRAY,0);
    auto draw=[](const char* fs){
        GLuint prog=glCreateProgram();
        glAttachShader(prog,shader(GL_VERTEX_SHADER,R"(#version 300 es
#extension GL_OVR_multiview2 : require
layout(num_views=2) in;
void main(){
    gl_Position=vec4((gl_VertexID==1)?3.0:-1.0,(gl_VertexID==2)?3.0:-1.0,(float(gl_ViewID_OVR)*2.0+1.0)/131072.0 + 0.99951171875,1.0);
})"));
        glAttachShader(prog,shader(GL_FRAGMENT_SHADER,fs));
        glLinkProgram(prog);
        char log[1024]={};glGetProgramInfoLog(prog,1024,nullptr,log);if(*log) puts(log);
        glUseProgram(prog);glDrawArrays(GL_TRIANGLES,0,3);
        printf("draw %x\n",glGetError());
    };
    glViewport(252,264,1176,1232);
    glEnable(GL_DEPTH_TEST);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    draw(R"(#version 300 es
#extension GL_OVR_multiview2 : require
precision highp float;
layout(location=0) out vec4 col;
void main(){float v=float(gl_ViewID_OVR);col=vec4(v,1.0-v,0.0,1.0);})");
    if(copy.capture()!=GL_NO_ERROR) return 6;
    GLenum depth=GL_DEPTH_ATTACHMENT;glInvalidateFramebuffer(GL_FRAMEBUFFER,1,&depth); glBindFramebuffer(GL_FRAMEBUFFER,0);
    GLuint prog=glCreateProgram();
    glAttachShader(prog,shader(GL_VERTEX_SHADER,R"(#version 300 es
void main(){gl_Position=vec4((gl_VertexID==1)?3.0:-1.0,(gl_VertexID==2)?3.0:-1.0,0.0,1.0);})"));
    glAttachShader(prog,shader(GL_FRAGMENT_SHADER,R"(#version 300 es
precision highp float;
uniform highp sampler2DArray depthTex, colorTex;
out vec4 result;
void main(){
    ivec3 a=ivec3(840,880,0),b=ivec3(840,880,1);
    result=vec4((texelFetch(depthTex,a,0).r-0.999755859375)*65536.0,(texelFetch(depthTex,b,0).r-0.999755859375)*65536.0,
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
