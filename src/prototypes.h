// The CUDA source contains recursive device functions. Make their prototypes
// available before parsing the bodies, preserving all instructions and names.
// Only the affected 01.00.00.50 module is rebuilt, entirely in process memory.
#include <vector>
#include <string>
#include <algorithm>
extern "C" __declspec(dllimport) int LZ4_decompress_safe(const char*,char*,int,int);
extern "C" __declspec(dllimport) int LZ4_compress_default(const char*,char*,int,int);
struct Bundle {uint32_t magic,version;const char* payload;void* unused;};
struct Header {uint32_t magic;uint16_t version,header;uint64_t bytes;};
struct Part {uint16_t kind,version;uint32_t header;uint64_t padded;uint32_t compressed;uint32_t meta[9];uint64_t raw;};
static_assert(sizeof(Part)==64);
struct PrototypeFix {
    Bundle adjusted{};
    std::vector<char> storage;
    bool prepare(const Bundle& b) {
        const auto* base=b.payload;
        auto& h=*reinterpret_cast<const Header*>(base);
        if(h.magic!=0xba55ed50 || h.version!=1 || h.header!=16 || h.bytes!=3675008) return false;
        storage.assign(base,base+h.header);
        const char* end=base+h.header+h.bytes;
        int fixed=0;
        for(auto p=base+h.header;p<end;){
            if(end-p<sizeof(Part)) return false;
            Part part{};
            memcpy(&part,p,sizeof(part));
            if((part.header!=88 && part.header!=72) || part.header+part.padded>h.bytes ||
               part.header+part.padded>uint64_t(end-p)) return false;
            auto next=p+part.header+part.padded;
            if(part.kind==1) {
                if(part.header!=88 || part.compressed!=275976 || part.raw!=1314047 ||
                   part.padded!=part.compressed) return false;
                std::string code(size_t(part.raw),0);
                if(LZ4_decompress_safe(p+part.header,code.data(),part.compressed,int(part.raw))!=part.raw) return false;
                auto first=code.find(".func enumerate_impl_v(");
                if(first==std::string::npos) return false;
                std::string decls;
                auto pos=first;
                for(int j=0;j<8;j++){
                    if(pos==std::string::npos) return false;
                    auto tail=code.find(')',pos);
                    if(tail==std::string::npos || tail-pos>2048) return false;
                    decls+=code.substr(pos,tail+1-pos)+";\r\n";
                    pos=code.find(".func enumerate_impl_",tail);
                }
                if(pos!=std::string::npos) return false;
                code.insert(first,decls);
                std::vector<char> compressed(code.size()+code.size()/255+16);
                int n=LZ4_compress_default(code.data(),compressed.data(),int(code.size()),int(compressed.size()));
                if(n<=0) return false;
                part.compressed=n;
                part.padded=(n+7)&~7u;
                part.raw=code.size();
                auto offset=storage.size();
                storage.insert(storage.end(),p,p+part.header);
                memcpy(storage.data()+offset,&part,sizeof(part));
                storage.insert(storage.end(),compressed.data(),compressed.data()+n);
                storage.resize(offset+part.header+part.padded,0);
                fixed++;
            } else if(part.kind==2) storage.insert(storage.end(),p,next);
            else return false;
            p=next;
        }
        if(fixed!=4) return false;
        Header updated=h;
        updated.bytes=storage.size()-h.header;
        memcpy(storage.data(),&updated,sizeof(updated));
        adjusted=b;
        adjusted.payload=storage.data();
        return true;
    }
};
extern "C" void** __cudaRegisterFatBinary(void* ptr) {
    auto forward=reinterpret_cast<decltype(&__cudaRegisterFatBinary)>(runtime("__cudaRegisterFatBinary"));
    const auto* b=static_cast<Bundle*>(ptr);
    if(b && b->magic==0x466243b1 && b->version==1 && b->payload &&
       reinterpret_cast<const Header*>(b->payload)->bytes==3675008) {
        try {
            static PrototypeFix fix;
            if(fix.adjusted.payload || fix.prepare(*b)) ptr=&fix.adjusted;
        }catch(...){ /* Keep the original module on allocation failure. */ }
    }
    return forward(ptr);
}
