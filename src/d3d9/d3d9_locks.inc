// SPDX-License-Identifier: MIT
// clang-format off
// NOLINTBEGIN
extern "C" void nfs_simd_stream_copy(uint8_t* dst, const uint8_t* src, size_t bytes);

struct ResourceLock {void* native;uint32_t guest,size,pitch,rowBytes,rows,flags;CompressedView compressed{};RECT rectangle{};uint32_t nativePitch{};uint32_t width{},height{},format{},level{};bool fullSurface{};};
std::map<uint64_t,ResourceLock> resourceLocks;
uint64_t lockKey(uint32_t object,uint32_t subresource){return (uint64_t(object)<<32)|subresource;}
uint32_t rowBytes(D3DFORMAT format,uint32_t width){
    switch(format){
    case D3DFMT_DXT1:return ((width+3)/4)*8;
    case D3DFMT_DXT2:case D3DFMT_DXT3:case D3DFMT_DXT4:case D3DFMT_DXT5:return ((width+3)/4)*16;
    case D3DFMT_R8G8B8:return width*3;
    case D3DFMT_A8:case D3DFMT_L8:case D3DFMT_P8:return width;
    case D3DFMT_R5G6B5:case D3DFMT_X1R5G5B5:case D3DFMT_A1R5G5B5:case D3DFMT_A4R4G4B4:
    case D3DFMT_X4R4G4B4:case D3DFMT_A8L8:case D3DFMT_L16:case D3DFMT_R16F:case D3DFMT_V8U8:return width*2;
    case D3DFMT_A8R8G8B8:case D3DFMT_X8R8G8B8:case D3DFMT_A8B8G8R8:case D3DFMT_X8B8G8R8:
    case D3DFMT_A2R10G10B10:case D3DFMT_A2B10G10R10:case D3DFMT_G16R16:case D3DFMT_R32F:
    case D3DFMT_G16R16F:case D3DFMT_Q8W8V8U8:case D3DFMT_V16U16:return width*4;
    case D3DFMT_A16B16G16R16:case D3DFMT_A16B16G16R16F:case D3DFMT_G32R32F:return width*8;
    case D3DFMT_A32B32G32R32F:return width*16;
    default:throw std::runtime_error("D3D9 lock pixel format pending: "+std::to_string(format));
    }
}
bool blockCompressed(D3DFORMAT format){return format>=D3DFMT_DXT1&&format<=D3DFMT_DXT5;}
HRESULT lockPixels(uint32_t address,uint32_t subresource,const D3DSURFACE_DESC& desc,
                   const D3DLOCKED_RECT& native,const RECT* rect,uint32_t flags,uint32_t output){
    uint32_t width=rect?rect->right-rect->left:desc.Width,height=rect?rect->bottom-rect->top:desc.Height;
    auto view=compressionView(address);
    if(view.texture){
        if(subresource){view.level=subresource%32;view.face=subresource/32;}
        auto& texture=*view.texture;uint32_t fullWidth=texture.mipWidth(view.level),fullHeight=texture.mipHeight(view.level);
        RECT region=rect?*rect:RECT{0,0,static_cast<LONG>(fullWidth),static_cast<LONG>(fullHeight)};
        if(region.left<0||region.top<0||region.right>static_cast<LONG>(fullWidth)||region.bottom>static_cast<LONG>(fullHeight)||region.right<=region.left||region.bottom<=region.top)
            throw std::runtime_error("Invalid compressed lock rectangle");
        if((region.left%4)||(region.top%4)||(region.right%4&&region.right!=static_cast<LONG>(fullWidth))||(region.bottom%4&&region.bottom!=static_cast<LONG>(fullHeight)))
            throw std::runtime_error("Compressed lock rectangle must follow block boundaries");
        if(native.Pitch<=0||static_cast<uint32_t>(native.Pitch)<static_cast<uint32_t>(region.right-region.left)*4)throw std::runtime_error("Invalid decoded texture pitch");
        uint32_t pitch=texture.pitch(view.level),rows=(region.bottom-region.top+3)/4,bytes=((region.right-region.left+3)/4)*texture.blockBytes();
        uint32_t temporary=allocateGuest(pitch*rows),offset=(region.top/4)*pitch+(region.left/4)*texture.blockBytes();auto& raw=texture.bytes(view.face,view.level);
        if(!(flags&D3DLOCK_DISCARD))for(uint32_t row=0;row<rows;++row)std::memcpy(static_cast<uint8_t*>(pointer(temporary))+row*pitch,raw.data()+offset+row*pitch,bytes);
        resourceLocks.emplace(lockKey(address,subresource),ResourceLock{native.pBits,temporary,pitch*rows,pitch,bytes,rows,flags,view,region,static_cast<uint32_t>(native.Pitch),fullWidth,fullHeight,texture.format,view.level,rect==nullptr});
        write(output,pitch);write(output+4,temporary);return D3D_OK;
    }
    uint32_t rows=blockCompressed(desc.Format)?(height+3)/4:height,bytes=rowBytes(desc.Format,width);
    if(native.Pitch<=0||static_cast<uint32_t>(native.Pitch)<bytes||!rows)throw std::runtime_error("Invalid D3D9 lock pitch");
    uint64_t size=uint64_t(native.Pitch)*rows;if(size>0x7fffffff)throw std::runtime_error("D3D9 lock allocation too large");
    uint32_t temporary=allocateGuest(size);
    if(!(flags&D3DLOCK_DISCARD))for(uint32_t row=0;row<rows;++row)std::memcpy(static_cast<uint8_t*>(pointer(temporary))+row*native.Pitch,static_cast<const uint8_t*>(native.pBits)+row*native.Pitch,bytes);
    resourceLocks.emplace(lockKey(address,subresource),ResourceLock{native.pBits,temporary,static_cast<uint32_t>(size),static_cast<uint32_t>(native.Pitch),bytes,rows,flags,{},RECT{},static_cast<uint32_t>(native.Pitch),desc.Width,desc.Height,desc.Format,subresource,rect==nullptr});
    write(output,native.Pitch);write(output+4,temporary);return D3D_OK;
}
void tryTextureOverride(uint32_t address,ResourceLock& data){
    if(!s_textureOverride||!s_primaryDevice||!data.fullSurface||data.level!=0||(data.flags&D3DLOCK_READONLY))return;
    auto found=objects.find(address);
    if(found==objects.end()||found->second.kind!=Kind::Texture||found->second.replacement||!data.width||!data.height)return;
    const uint8_t* pixels=data.compressed.texture?static_cast<const uint8_t*>(pointer(data.guest)):static_cast<const uint8_t*>(data.native);
    if(!pixels)return;
    HaldxD3D9TextureUpload upload{};
    upload.width=data.width;upload.height=data.height;upload.levels=1;upload.format=data.format;
    upload.pixels=pixels;upload.pitch=data.pitch;upload.size=size_t(data.rows)*data.pitch;
    HaldxD3D9TextureReplacement replacement{};
    if(!s_textureOverride(s_textureOverrideUser,&upload,&replacement))return;
    const uint32_t format=replacement.format?replacement.format:21u;
    if(!replacement.width||!replacement.height||!replacement.levels||!replacement.level_count)return;
    const HaldxD3D9TextureLevel& base=replacement.levels[0];
    if(!base.pixels)return;
    auto pow2=[](uint32_t v){return v&&!(v&(v-1u));};
    const bool compressed=format==0x31545844u||format==0x33545844u||format==0x35545844u;
    uint32_t levels=replacement.level_count;
    const bool generateMips=format==21u&&replacement.level_count==1;
    if(generateMips&&pow2(replacement.width)&&pow2(replacement.height)){
        levels=1;
        uint32_t largest=std::max(replacement.width,replacement.height);
        while(largest>1u){largest>>=1; ++levels;}
    }
    IDirect3DTexture9* texture=nullptr;
    if(FAILED(s_primaryDevice->CreateTexture(replacement.width,replacement.height,levels,0,static_cast<D3DFORMAT>(format),D3DPOOL_MANAGED,&texture,nullptr))||!texture)return;
    if(generateMips){
        if(base.pitch<replacement.width*4u){texture->Release();return;}
        std::vector<uint8_t> current(size_t(replacement.width)*replacement.height*4u);
        for(uint32_t y=0;y<replacement.height;++y)
            std::memcpy(current.data()+size_t(y)*replacement.width*4u,base.pixels+size_t(y)*base.pitch,size_t(replacement.width)*4u);
        uint32_t width=replacement.width,height=replacement.height;
        for(uint32_t level=0;level<levels;++level){
            if(level){
                const uint32_t nextW=std::max(1u,width/2u),nextH=std::max(1u,height/2u);
                std::vector<uint8_t> next(size_t(nextW)*nextH*4u);
                for(uint32_t y=0;y<nextH;++y)for(uint32_t x=0;x<nextW;++x){
                    const uint32_t x0=std::min(2u*x,width-1u),x1=std::min(2u*x+1u,width-1u);
                    const uint32_t y0=std::min(2u*y,height-1u),y1=std::min(2u*y+1u,height-1u);
                    for(uint32_t c=0;c<4u;++c){
                        const uint32_t sum=uint32_t(current[(size_t(y0)*width+x0)*4u+c])+
                                           current[(size_t(y0)*width+x1)*4u+c]+
                                           current[(size_t(y1)*width+x0)*4u+c]+
                                           current[(size_t(y1)*width+x1)*4u+c];
                        next[(size_t(y)*nextW+x)*4u+c]=static_cast<uint8_t>((sum+2u)/4u);
                    }
                }
                current.swap(next);width=nextW;height=nextH;
            }
            D3DLOCKED_RECT locked{};
            if(FAILED(texture->LockRect(level,&locked,nullptr,0))){
                texture->Release();return;
            }
            for(uint32_t y=0;y<height;++y)
                std::memcpy(static_cast<uint8_t*>(locked.pBits)+size_t(y)*locked.Pitch,current.data()+size_t(y)*width*4u,size_t(width)*4u);
            texture->UnlockRect(level);
        }
    }else{
        const uint32_t blockBytes=format==0x31545844u?8u:16u;
        for(uint32_t level=0;level<levels;++level){
            const uint32_t lw=std::max(1u,replacement.width>>level);
            const uint32_t lh=std::max(1u,replacement.height>>level);
            const uint32_t rows=compressed?(lh+3u)/4u:lh;
            const uint32_t rowBytes=compressed?((lw+3u)/4u)*blockBytes:lw*4u;
            const HaldxD3D9TextureLevel& src=replacement.levels[level];
            if(!src.pixels||(src.pitch&&src.pitch<rowBytes)){texture->Release();return;}
            const uint32_t sourcePitch=src.pitch?src.pitch:rowBytes;
            D3DLOCKED_RECT locked{};
            if(FAILED(texture->LockRect(level,&locked,nullptr,0))){
                texture->Release();return;
            }
            for(uint32_t y=0;y<rows;++y)
                std::memcpy(static_cast<uint8_t*>(locked.pBits)+size_t(y)*locked.Pitch,src.pixels+size_t(y)*sourcePitch,rowBytes);
            texture->UnlockRect(level);
        }
    }
    found->second.replacement=texture;
    s_textureReplacements.fetch_add(1,std::memory_order_relaxed);
}
void copyLockBack(uint32_t address,uint32_t subresource){
    auto lock=resourceLocks.find(lockKey(address,subresource));if(lock==resourceLocks.end())throw std::runtime_error("D3D9 unlock without guest lock");
    auto& data=lock->second;if(!(data.flags&D3DLOCK_READONLY))for(uint32_t row=0;row<data.rows;++row)
        if(!data.compressed.texture)nfs_simd_stream_copy(static_cast<uint8_t*>(data.native)+row*data.pitch,static_cast<const uint8_t*>(pointer(data.guest))+row*data.pitch,data.rowBytes);
    if(data.compressed.texture&&!(data.flags&D3DLOCK_READONLY)){
        auto& texture=*data.compressed.texture;auto& raw=texture.bytes(data.compressed.face,data.compressed.level);
        uint32_t offset=(data.rectangle.top/4)*data.pitch+(data.rectangle.left/4)*texture.blockBytes();
        for(uint32_t row=0;row<data.rows;++row)std::memcpy(raw.data()+offset+row*data.pitch,static_cast<const uint8_t*>(pointer(data.guest))+row*data.pitch,data.rowBytes);
        uint32_t width=texture.mipWidth(data.compressed.level),height=texture.mipHeight(data.compressed.level);
        try {
            static auto s_decode_strided = reinterpret_cast<int(*)(unsigned, uint32_t, uint32_t, const uint8_t*, size_t, uint8_t*, uint32_t)>(
                dlsym(RTLD_DEFAULT, "nfs_tex_decode_strided")
            );
            if(data.native && s_decode_strided && data.rectangle.left == 0 && data.rectangle.top == 0 &&
               data.rectangle.right == (LONG)width && data.rectangle.bottom == (LONG)height) {
                s_decode_strided(texture.mode(), width, height, raw.data(), raw.size(),
                                 static_cast<uint8_t*>(data.native), data.nativePitch);
            } else {
                auto pixels=decodeDXT(texture.mode(),width,height,raw.data(),raw.size());
                if(data.native&&!pixels.empty()){
                    for(int32_t row=0;row<data.rectangle.bottom-data.rectangle.top;++row)
                        std::memcpy(static_cast<uint8_t*>(data.native)+row*data.nativePitch,pixels.data()+((size_t(data.rectangle.top)+row)*width+data.rectangle.left)*4,(data.rectangle.right-data.rectangle.left)*4);
                }
            }
        } catch(const std::exception& e) {
            NFS_RUNTIME_LOG(ANDROID_LOG_WARN,"haldx","DXT decode failed for %ux%u level %u: %s",width,height,data.compressed.level,e.what());
        }
        if (s_progressCallback) s_progressCallback();
    }
    tryTextureOverride(address,data);
}
void releaseLock(uint32_t address,uint32_t subresource){auto lock=resourceLocks.find(lockKey(address,subresource));if(lock!=resourceLocks.end()){freeGuest(lock->second.guest);resourceLocks.erase(lock);}}
HRESULT lockTexture(uint32_t address,uint32_t level,uint32_t output,const RECT* rect,uint32_t flags){
    if(!output||resourceLocks.count(lockKey(address,level)))return D3DERR_INVALIDCALL;
    auto texture=nativeObject<IDirect3DTexture9>(address);D3DSURFACE_DESC desc{};HRESULT status=texture->GetLevelDesc(level,&desc);if(FAILED(status))return status;
    D3DLOCKED_RECT lock{};status=texture->LockRect(level,&lock,rect,flags);if(FAILED(status))return status;
    return lockPixels(address,level,desc,lock,rect,flags,output);
}
HRESULT lockCube(uint32_t address,uint32_t face,uint32_t level,uint32_t output,const RECT* rect,uint32_t flags){
    uint32_t subresource=face*32+level;if(!output||resourceLocks.count(lockKey(address,subresource)))return D3DERR_INVALIDCALL;
    auto texture=nativeObject<IDirect3DCubeTexture9>(address);D3DSURFACE_DESC desc{};HRESULT status=texture->GetLevelDesc(level,&desc);if(FAILED(status))return status;
    D3DLOCKED_RECT lock{};status=texture->LockRect(static_cast<D3DCUBEMAP_FACES>(face),level,&lock,rect,flags);if(FAILED(status))return status;
    return lockPixels(address,subresource,desc,lock,rect,flags,output);
}
HRESULT lockSurface(uint32_t address,uint32_t output,const RECT* rect,uint32_t flags){
    if(!output||resourceLocks.count(lockKey(address,0)))return D3DERR_INVALIDCALL;
    auto surface=nativeObject<IDirect3DSurface9>(address);D3DSURFACE_DESC desc{};HRESULT status=surface->GetDesc(&desc);if(FAILED(status))return status;
    D3DLOCKED_RECT lock{};status=surface->LockRect(&lock,rect,flags);if(FAILED(status))return status;return lockPixels(address,0,desc,lock,rect,flags,output);
}
template<class Buffer,class Desc>HRESULT lockBuffer(uint32_t address,uint32_t offset,uint32_t size,uint32_t output,uint32_t flags){
    if(!output||resourceLocks.count(lockKey(address,0)))return D3DERR_INVALIDCALL;
    auto buffer=nativeObject<Buffer>(address);Desc desc{};HRESULT status=buffer->GetDesc(&desc);if(FAILED(status))return status;
    void* native=nullptr;status=buffer->Lock(offset,size,&native,flags);if(FAILED(status))return status;
    if(!size)size=desc.Size-offset;uint32_t temporary=allocateGuest(size);
    if(!(flags&D3DLOCK_DISCARD))nfs_simd_stream_copy(static_cast<uint8_t*>(pointer(temporary)),static_cast<const uint8_t*>(native),size);
    resourceLocks.emplace(lockKey(address,0),ResourceLock{native,temporary,size,size,size,1,flags});write(output,temporary);return D3D_OK;
}
// NOLINTEND
// clang-format on
