#pragma once
#include "native_water_scene_layout.hpp"
#include <cstddef>
#include <cstdint>
#include <vector>
#include <algorithm>

// Bounded inspection of native-owned Scene graphs. The owner selects the
// component and child arrays from the admitted Scene layout.
// A root lease owns its native child arrays. This never makes native calls and
// is not a substitute for acquiring that lease/current world provenance.
namespace pywel::water_scene_walk {
struct Component {uintptr_t object=0,type=0;};
struct Node {uintptr_t scene=0,type=0;size_t parent=0;std::vector<Component> components;};
struct Mesh {uintptr_t scene=0,component=0;};
struct Graph {std::vector<Node> nodes;std::vector<Mesh> meshes;};
struct Limits {size_t nodes=512,components=4096,depth=32;};
template<class Read> bool Inspect(uintptr_t root,uintptr_t rootType,uintptr_t meshType,
    bool fresh,Read read,Graph& output,Limits limits={},NativeWaterSceneLayout layout={}){
    Graph result;size_t componentCount=0;
    auto pointer=[](uintptr_t p){return p>=0x10000&&p<=0x00007FFFFFFEFFFFull;};
    auto walk=[&](auto&& self,uintptr_t scene,size_t parent,size_t depth)->bool{
        if(!pointer(scene)||depth>limits.depth||result.nodes.size()>=limits.nodes)return false;
        for(const auto& n:result.nodes)if(n.scene==scene)return false; // cycle/shared Scene ownership
        Node node;node.scene=scene;node.parent=parent;uint8_t dead=1,atomic=0;
        if(!read(&node.type,scene,8)||!pointer(node.type)||
           !read(&dead,scene+0x3D,1)||dead||!read(&atomic,scene+0x3C,1)||atomic!=1)return false;
        if(!depth&&node.type!=rootType)return false;
        if(fresh){uintptr_t owner=0,container=0;
            if(!read(&owner,scene+0x78,8)||owner||!read(&container,scene+0x108,8)||container)return false;
        }
        uint32_t count=0;uintptr_t data=0;
        if(!read(&count,scene+layout.component_count,4)||count>limits.components-componentCount||
           !read(&data,scene+layout.components,8)||(count&&!pointer(data)))return false;
        for(uint32_t i=0;i<count;++i){Component c;
            if(!read(&c.object,data+size_t(i)*8,8))return false;
            if(c.object&&(!pointer(c.object)||!read(&c.type,c.object,8)||!pointer(c.type)))return false;
            node.components.push_back(c);++componentCount;
            if(c.type==meshType){
                if(fresh)for(unsigned off:{0x240u,0x248u,0x280u}){uintptr_t a=0;
                    if(!read(&a,c.object+off,8)||a)return false;
                }
                result.meshes.push_back({scene,c.object});
            }
        }
        const auto index=result.nodes.size();result.nodes.push_back(std::move(node));
        if(!read(&count,scene+layout.child_count,4)||count>limits.nodes-result.nodes.size()||
           !read(&data,scene+layout.children,8)||(count&&!pointer(data)))return false;
        for(uint32_t i=0;i<count;++i){uintptr_t child=0;
            if(!read(&child,data+size_t(i)*8,8))return false;
            if(!child){if(result.nodes.size()>=limits.nodes)return false;Node empty;empty.parent=index;result.nodes.push_back(std::move(empty));continue;}
            if(!self(self,child,index,depth+1))return false;
        }return true;
    };
    if(!rootType||!meshType||!limits.nodes||!limits.components||!walk(walk,root,0,0))return false;
    output=std::move(result);return true;
}
inline bool EquivalentFresh(const Graph& source,const Graph& fresh){
    if(source.nodes.empty()||source.nodes.size()!=fresh.nodes.size()||source.meshes.size()!=fresh.meshes.size())return false;
    for(size_t i=0;i<source.nodes.size();++i){const auto& a=source.nodes[i];const auto& b=fresh.nodes[i];
        if(a.type!=b.type||a.parent!=b.parent||a.components.size()!=b.components.size()||bool(a.scene)!=bool(b.scene))return false;
        if(a.scene){for(const auto& n:source.nodes)if(n.scene==b.scene)return false;}
        for(size_t j=0;j<a.components.size();++j){const auto& x=a.components[j];const auto& y=b.components[j];
            if(x.type!=y.type||bool(x.object)!=bool(y.object))return false;
            if(y.object)for(const auto& n:source.nodes)for(const auto& c:n.components)if(c.object==y.object)return false;
        }
    }return true;
}
}
