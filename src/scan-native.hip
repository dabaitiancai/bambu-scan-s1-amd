// Independent GPU implementations for the tested Scan 01.00.00.50 operators.
// All pointers passed through scanOp are HIP device pointers, except the
// array of argument addresses itself. No CUDA context or ZLUDA is required.
#include <hip/hip_runtime.h>
#include <cstdint>
#include <cstring>
#include <cmath>
using U8=uint8_t;
using U16=uint16_t;
using U32=uint32_t;
using U64=uint64_t;
__device__ inline int index1d(){return blockIdx.x*blockDim.x+threadIdx.x;}
__device__ inline U8 sat(float v){return U8(fmaxf(0.f,fminf(255.f,v)));}

enum Color {HSV, YCC, WHITE, CONTRAST, SATURATION, GRAY};
__global__ void color(Color op,const U8* src,U8* dst,int n,float a,float b,float c){
    const int i=index1d();
    if(i>=n) return;
    float x=src[3*i], y=src[3*i+1], z=src[3*i+2];
    if(op==GRAY){
        // This Scan grayscale variant uses 0.117 for the first channel.
        dst[i]=U8(int(float(fma(double(x),.117,fma(double(z),.299,double(y)*.587)))));
        return;
    }
    auto d=dst+3*i;
    if(op==YCC){
        d[0]=U8(fmaf(x,.097906f,fmaf(z,.256788f,y*.504129f))+16.f);
        d[1]=U8(fmaf(x,.439216f,fmaf(z,-.148223f,y*(-.290993f)))+128.f);
        d[2]=U8(fmaf(x,-.071427f,fmaf(z,.439216f,y*(-.367788f)))+128.f);
    }else if(op==HSV){
        float r=z/255.f,g=y/255.f,bl=x/255.f;
        float v=fmaxf(r,fmaxf(g,bl)),diff=v-fminf(r,fminf(g,bl));
        float hue=0;
        if(diff>0){
            hue=60.f*(v==r?(g-bl)/diff:(v==g?(bl-r)/diff+2.f:(r-g)/diff+4.f));
            if(hue<0) hue+=360.f;
        }
        d[0]=U8(hue*.5f);d[1]=v>0?U8((diff/v)*255.f):0;d[2]=U8(v*255.f);
    }else if(op==WHITE){
        d[0]=max(1,int(sat(a*x))); d[1]=max(1,int(sat(b*y))); d[2]=max(1,int(sat(c*z)));
    }else{
        float base=op==CONTRAST?128.f:fmaf(z,.114f,fmaf(x,.299f,y*.587f));
        d[0]=sat(fmaf(x-base,a,base));
        d[1]=sat(fmaf(y-base,a,base));
        d[2]=sat(fmaf(z-base,a,base));
    }
}

enum Filter {SOBEL, CENSUS, SYMMETRIC, MEDIAN};
template <class T>
__global__ void filter(Filter op,const T* image,void* dst,int w,int h,int pitch){
    int i=index1d();
    if(i>=w*h) return;
    int x=i%w,y=i/w;
    auto p=image+y*pitch+x;
    bool border=x<1||y<1||x>=w-1||y>=h-1;
    if(op==MEDIAN){
        T value=0;
        if(!border){
            T q[9]; int n=0;
            for(int dy=-1;dy<=1;++dy) for(int dx=-1;dx<=1;++dx){
                T v=p[dy*pitch+dx]; int j=n++;
                while(j>0 && q[j-1]>v){q[j]=q[j-1];--j;}
                q[j]=v;
            }
            value=q[4];
        }
        static_cast<T*>(dst)[y*pitch+x]=value;
    }else if(op==SOBEL){
        if(border)return;
        int gx=int(p[1-pitch]-p[-1-pitch])+2*int(p[1]-p[-1])+int(p[pitch+1]-p[pitch-1]);
        int gy=int(p[pitch+1]-p[1-pitch])+2*int(p[pitch]-p[-pitch])+int(p[pitch-1]-p[-pitch-1]);
        static_cast<U8*>(dst)[y*pitch+x]=min(255,abs(gx)+abs(gy));
    }else if(x>=3 && y>=3 && x<w-3 && y<h-3){
        U64 bits=0;
        for(int dy=-3;dy<=3;++dy) for(int dx=-3;dx<=3;++dx){
            int k=dy*pitch+dx;
            if(op==CENSUS && dx && dy) bits=2*bits+(p[k]<p[0]);
            if(op==SYMMETRIC && (dy<0 || (!dy && dx<0))) bits=2*bits+(p[k]>p[-k]);
        }
        if(op==CENSUS) static_cast<U64*>(dst)[y*pitch+x]=bits;
        else static_cast<U32*>(dst)[y*pitch+x]=U32(bits);
    }
}

__global__ void transform(const float* points,int n,float* out,const double* m){
    int i=index1d(); if(i>=n)return;
    for(int off=1;off<=4;off+=3){
        int j=i*7+off;
        double x=points[j],y=points[j+1],z=points[j+2];
        for(int k=0;k<3;++k)
            out[j+k]=float(x*m[k]+y*m[k+4]+z*m[k+8]+(off==1?m[k+12]:0.));
    }
}
__global__ void unpack(const U64* source,U32* rgb,U32* depth,int n){
    int i=index1d(); if(i>=n)return;
    U64 pixel=source[i];rgb[i]=U32(pixel);depth[i]=U32(pixel>>32);
}
__global__ void clearTarget(U64* dst,U64 value,int n){
    int i=index1d(); if(i<n)dst[i]=value;
}
__global__ void csr(const int* rows,const int* cols,const float* values,const float* x,float* y,int n){
    int i=index1d();if(i>=n)return;
    float sum=0;
    for(int j=rows[i];j<rows[i+1];++j)sum=fmaf(values[j],x[cols[j]],sum);
    y[i]=sum;
}
template<class T> static T arg(void** params,int i){return *static_cast<T*>(params[i]);}
#define A(t,i) arg<t>(params,i)
extern "C"
#ifndef __HIP_DEVICE_COMPILE__
__declspec(dllexport)
#endif
int scanOp(int op,int bits,void** params,hipStream_t stream){
    if(!params || op<0 || op>13)return hipErrorInvalidValue;
    auto blocks=[](int n){return (n+255)/256;};
    if(op<=5){
        bool inplace=op>=2 && op<=4;
        int n=inplace?A(int,1)*A(int,2):A(int,2)*A(int,3);
        color<<<blocks(n),256,0,stream>>>(Color(op),A(U8*,0),inplace?A(U8*,0):A(U8*,1),n,
            inplace?A(float,3):0,op==2?A(float,4):0,op==2?A(float,5):0);
    }else if(op<=9){
        int w=A(int,2),h=A(int,3),pitch=A(int,4);
        if(w<=0 || h<=0 || w!=pitch || w>32768 || h>32768)return hipErrorInvalidValue;
        int src=op==9?0:1;
        #define RUN(t) filter<t><<<blocks(w*h),256,0,stream>>>(Filter(op-6),A(t*,src),A(void*,1-src),w,h,pitch)
        if(bits==8){RUN(U8);}else if(bits==16){RUN(U16);}else if(bits==32){RUN(U32);}else return hipErrorInvalidValue;
        #undef RUN
    }else if(op==10){
        int n=A(int,3)*A(int,4);
        unpack<<<blocks(n),256,0,stream>>>(A(U64*,0),A(U32*,1),A(U32*,2),n);
    }else if(op==11){
        int n=A(int,2);clearTarget<<<blocks(n),256,0,stream>>>(A(U64*,0),A(U64,1),n);
    }else if(op==12){
        int n=A(int,1);transform<<<blocks(n),256,0,stream>>>(A(float*,0),n,A(float*,2),A(double*,3));
    }else{
        int n=A(int,5);
        csr<<<blocks(n),256,0,stream>>>(A(int*,0),A(int*,1),A(float*,2),A(float*,3),A(float*,4),n);
    }
    return hipGetLastError();
}
