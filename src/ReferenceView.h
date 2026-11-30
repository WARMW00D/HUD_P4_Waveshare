// Pixel assets and 26.6 font metrics generated from the Python v0.2.58 renderer.
struct Glyph {uint32_t code,offset;int16_t left,top,width,height,advance;};
struct Pair {uint32_t key;int16_t adjust;};
struct Face {const uint8_t *alpha;const Glyph *glyph;int count,asc,desc;const Pair *pairs;int pairCount;};
struct Packed {const uint8_t *bytes;uint32_t size;int x,y,w,h,width,height,parent;};
#include "ReferencePixels.h"
uint32_t nextCode(const char *&p){
    unsigned c=uint8_t(*p++);if(c<128)return c;int n=c>=240?3:c>=224?2:c>=192?1:0;c&=n==3?7:n==2?15:31;
    while(n--&&(*p&0xc0)==0x80)c=c*64+(uint8_t(*p++)&63);return c;
}
const Glyph *glyph(const Face&f,uint32_t code){
    auto end=f.glyph+f.count;auto g=std::lower_bound(f.glyph,end,code,[](const Glyph&g,uint32_t v){return g.code<v;});
    return g!=end&&g->code==code?g:code=='?'?nullptr:glyph(f,'?');
}
int kern(const Face&f,uint32_t a,uint32_t b){
    uint32_t key=(a<<16)|b;auto end=f.pairs+f.pairCount;
    auto p=std::lower_bound(f.pairs,end,key,[](const Pair&p,uint32_t k){return p.key<k;});
    return p!=end&&p->key==key?p->adjust:0;
}
float measure(const Face&f,const char*s){int w=0;uint32_t prev=0;
    while(*s){auto c=nextCode(s);auto g=glyph(f,c);if(g)w+=kern(f,prev,c)+g->advance;prev=c;}return w/64.f;}
int textTop(const Face&f,const char*s){int t=0;while(*s){auto g=glyph(f,nextCode(s));if(g)t=std::min<int>(t,g->top);}return -t;}
void label(Painter p,const Face&f,const char*s,float x,int baseline,uint32_t ink,int left=0,int right=W){
    const auto &clip=*p.ctx->clip_area,&box=*p.ctx->buf_area;int stride=lv_area_get_width(&box);
    auto pixels=static_cast<lv_color_t*>(p.ctx->buf);auto color=lv_color_hex(ink);
    left=std::max({left,int(box.x1),int(clip.x1)});right=std::min({right,int(box.x2)+1,int(clip.x2)+1});
    uint32_t prev=0;float pen=x;
    while(*s){auto c=nextCode(s);auto g=glyph(f,c);if(!g)continue;pen+=kern(f,prev,c)/64.f;prev=c;
        int gx=int(std::floor(pen+.5f))+g->left,gy=baseline+g->top;pen+=g->advance/64.f;
        for(int y=std::max({gy,int(box.y1),int(clip.y1)});y<std::min({gy+g->height,int(box.y2)+1,int(clip.y2)+1});++y){
            auto row=pixels+(y-box.y1)*stride;
            for(int xx=std::max(left,gx);xx<std::min(right,gx+g->width);++xx){
                int j=(y-gy)*g->width+xx-gx;int a=f.alpha[g->offset+j];
                if(a){
                    auto &dst=row[xx-box.x1];
                    if(a==255)dst=color;
                    else if(!dst.full)dst=lv_color_make((((ink>>16)&255)*a+127)/255,(((ink>>8)&255)*a+127)/255,((ink&255)*a+127)/255);
                    else dst=lv_color_mix(color,dst,a);
                }
            }
        }
    }
}
void middle(Painter p,const Face&f,const char*s,float x,int y,uint32_t ink=white,bool centered=false){
    label(p,f,s,x-(centered?std::round(measure(f,s)/2):0),y+(f.asc-f.desc+1)/2,ink);
}
// Each cache stores one fully reconstructed sprite. Deltas refer to a parent
// in the same table. All blocks are produced offline, independent of CAN input.
struct SpriteCache {
    const Packed *current=nullptr;std::vector<uint8_t> image,patch;lv_img_dsc_t descriptor{};
    void unpack(const Packed&v){
        if(!v.size)return;patch.resize(3*v.w*v.h);const auto *in=v.bytes,*end=in+v.size;auto out=patch.data();
        auto run=[&](int n){if(n==15){int b;do{b=*in++;n+=b;}while(b==255);}return n;};
        while(in<end){int token=*in++,n=run(token>>4);std::memcpy(out,in,n);in+=n;out+=n;if(in==end)break;
            int dist=in[0]+256*in[1];in+=2;n=4+run(token&15);
            for(int j=0;j<n;++j){*out=*(out-dist);++out;}}
        for(int y=0;y<v.h;++y){auto dst=image.data()+3*((v.y+y)*v.width+v.x),src=patch.data()+3*y*v.w;
            if(v.parent<0)std::memcpy(dst,src,3*v.w);else for(int j=0;j<3*v.w;++j)dst[j]^=src[j];}
    }
    void draw(Painter p,const Packed *table,int index,int x,int y){
        auto &v=table[index];if(current!=&v){
            lv_img_cache_invalidate_src(&descriptor);image.assign(3*v.width*v.height,0);
            int chain[18],n=0;for(int k=index;k>=0;k=table[k].parent)chain[n++]=k;
            while(n)unpack(table[chain[--n]]);
            descriptor.header.cf=LV_IMG_CF_TRUE_COLOR_ALPHA;descriptor.header.w=v.width;descriptor.header.h=v.height;
            descriptor.data=image.data();descriptor.data_size=image.size();current=&v;}
        p.asset({&descriptor,0,0},x,y);
    }
};
SpriteCache egoCache,bodyCache,leadCache,cueCache,signCache[3],halfCache[2],accCache,waveCache;
const Packed *const egoTables[]={ego0,ego1,ego2,ego3,ego4,ego5,ego6,ego7,ego8};

void sign(Painter p,int x,int y,int r,int speed,int slot){
    if(!speed)return;
    if(r==24 && speed>0 && speed<=255){signCache[slot].draw(p,cameraSign,speed-1,x-r-1,y-r-1);return;}
    if(r==50 && speed<=-33 && speed>=-257){signCache[slot].draw(p,rawSign,-speed-33,x-r-1,y-r-1);return;}
    auto table=r==50?sign50:r==35?sign35:sign24;
    int idx=speed==-1?0:speed==7?1:speed>0&&speed<=250&&speed%5==0?1+speed/5:-1;
    if(idx>=0){signCache[slot].draw(p,table,idx,x-r-1,y-r-1);return;}
    p.rect(x-r,y-r,2*r,2*r,speed<0?0xb9bec2:0xff1723,LV_RADIUS_CIRCLE);
    int inner=r-(speed<0?2:std::lround(r*.18f));p.rect(x-inner,y-inner,2*inner,2*inner,0xfafafa,LV_RADIUS_CIRCLE);
    char number[12];snprintf(number,sizeof(number),"%d",speed<0?-speed-2:speed);middle(p,a37,number,x,y,0x545a60,true);
}
void center(Painter p,const HudState&s){
    using namespace hudArt;p.asset(arc0,474,111);p.asset(arc1,W-474-arc1.image->header.w,111);
    char val[24];if(s.speed<0)strcpy(val,"--");else snprintf(val,sizeof(val),"%d",s.speed);
    middle(p,measure(n140,val)>231?n134:n140,val,640,176,white,true);middle(p,n27,"km/h",640,250,0xbcbfc3,true);
    sign(p,s.secondarySign?604:640,324,50,s.primarySign,0);sign(p,s.primarySign?698:640,324,s.primarySign?35:50,s.secondarySign,1);
    if(s.cameraDistance<0)return;p.asset(cameraAccent,640-cameraAccent.image->header.w/2,60);
    snprintf(val,sizeof(val),"%d m",s.cameraDistance);int dw=std::lround(measure(n30b,val)),w=cameraIcon.image->header.w;
    int limit=s.cameraLimit>0?86+std::lround(measure(n19,"km/h")):0,x=640-(w+25+dw+limit)/2;
    p.asset(cameraIcon,x,17);x+=w+8;p.rect(x,30,1,27,0xe0e3e6);x+=17;middle(p,n30b,val,x,43,amber);
    if(limit){x+=dw+16;p.rect(x,30,1,27,0xe0e3e6);sign(p,x+40,43,24,s.cameraLimit,2);middle(p,n19,"km/h",x+70,43);}
}
void assistant(Painter p,const HudState&s,const PreferencesHud&prefs){
    constexpr int cx=1062,roof=265;
    int l=std::min<int>(s.laneLeft,3),r=std::min<int>(s.laneRight,3);
    halfCache[0].draw(p,half0,l*4+r,cx-216,207);halfCache[1].draw(p,half1,l*4+r,cx,207);
    bool blink=(uint64_t(frameTime)*22/10000)%2==0,left=blink&&(s.hazard||s.left),right=blink&&(s.hazard||s.right);
    int color=s.hazard||(left&&right)?2:prefs.amber?1:0;
    if(left)p.asset(hudArt::turn[color][0],28,0);if(right)p.asset(hudArt::turn[color][1],1172,0);
    if(s.accStatus==3||s.accStatus==4||(s.accStatus==2&&s.accSpeed>0)){
        int k=s.accStatus-2;char val[12];if(s.accSpeed<0)strcpy(val,"--");else snprintf(val,sizeof(val),"%d",s.accSpeed);
        int iw=accIcon[k].width;float total=iw+33+measure(n23,"ACC")+13+measure(n37b,val)+9+measure(n23,"km/h");
        float x=cx-std::nearbyint(total/2);accCache.draw(p,accIcon,k,int(x),97);x+=iw+15;p.rect(int(x),101,2,35,white);x+=18;
        auto ink=s.accStatus==2?0x8b939a:white;label(p,n23,"ACC",x,131,ink);x+=measure(n23,"ACC")+13;
        label(p,n37b,val,x,131,ink);x+=measure(n37b,val)+9;label(p,n23,"km/h",x,131,ink);}
    float a=std::abs(s.steer);int target=l||r?0:(a>=15)+(a>=30)+(a>=45)+(a>=65);
    if(s.steer>0)target=-target;if(yaw==99){yaw=target;yawAt=frameTime;}
    else if(yaw!=target&&frameTime-yawAt>=110){yaw+=target>yaw?1:-1;yawAt=frameTime;}
    int lamps=s.brake+2*left+4*right+8*s.reverse;auto poses=egoTables[yaw+4];
    p.asset(hudArt::reflection,cx-hudArt::reflection.image->header.w/2-2*yaw,roof+102);
    egoCache.draw(p,poses,lamps,cx-poses[lamps].width/2,roof);
    int source=!hudConfig::isMqb&&s.accDistance>0&&s.accDistance<511?1:s.accIndex>0&&s.accIndex<1022?2:0,bottom=0;
    if(source){float raw=source==1?s.accDistance:s.accIndex;auto dt=frameTime-leadAt;
        if(source!=oldSource || dt>2000) {
            smoothLead=raw;
        } else {
            const float elapsedMs=static_cast<float>(std::min(dt,uint32_t(250)));
            smoothLead+=(raw-smoothLead)*(1-std::exp(-elapsedMs/250.f));
        }
        leadAt=frameTime;float k=source==1?25.f/(smoothLead+25):std::clamp((1021.f-smoothLead)/920,0.f,1.f);
        bottom=std::nearbyint(std::min(236.f,220+k*(source==1?42:16)));
        int h=std::clamp<int>(std::nearbyint(60*(source==1?.35f+.83f*k:.31f+.24f*k)),18,71);
        auto art=s.accWarning||(source==1&&smoothLead<=10)?lead1:lead0;leadCache.draw(p,art,h-18,cx-art[h-18].width/2,bottom-h);}
    oldSource=source;if(s.accStatus==3){int k=bottom?bottom-219:0;waveCache.draw(p,waves,k,cx-waves[k].width/2,bottom?bottom+4:215);}
    if(s.sideLeft){p.asset(hudArt::side00,0,0);p.asset(hudArt::side01,0,0);}
    if(s.sideRight){p.asset(hudArt::side10,0,0);p.asset(hudArt::side11,0,0);}
}
std::string shortStreet(const char *s){
    static const char *words[][2]={{"улица","ул."},{"проспект","пр-т"},{"переулок","пер."},{"шоссе","ш."},{"набережная","наб."},{"площадь","пл."},{"бульвар","бул."},{"проезд","пр-д"},{"тупик","туп."},{"километр","км"}};
    std::string out;while(*s){if(uint8_t(*s)<=32){while(*s&&uint8_t(*s)<=32)++s;if(!out.empty()&&*s)out+=' ';continue;}
        const char *start=s;auto c=nextCode(s);
        if(c==0x2026){out+="...";continue;}
        if(c<0x400||c>0x4ff){out.append(start,s-start);continue;}
        std::string lower;for(;;){if(c>=0x410&&c<=0x42f)c+=32;else if(c==0x401)c=0x451;
            lower+=char(0xc0|(c>>6));lower+=char(0x80|(c&63));if(!*s)break;
            const char *t=s;c=nextCode(t);if(c<0x400||c>0x4ff)break;s=t;}
        const char *replace=nullptr;for(auto &w:words)if(lower==w[0]){replace=w[1];break;}
        if(replace)out+=replace;else out.append(start,s-start);}return out;
}
void marquee(Painter p,const std::string&s,std::string&old,uint32_t&at,const Face&f,int x,int baseline,int room,uint32_t ink,int extra){
    if(s!=old){old=s;at=frameTime;}if(s.empty()||room<=0)return;
    if(&f==&n23b && s.find("→")!=std::string::npos){
        struct Run{std::string text;const Face *face;int top;};
        std::vector<Run> runs;size_t start=0;float width=0;
        auto add=[&](std::string t,const Face &face,int shift){
            if(t.empty())return;int top=textTop(face,t.c_str())+shift;
            width+=measure(face,t.c_str());runs.push_back({t,&face,top});};
        while(start<s.size()){
            auto split=s.find("→",start);
            add(s.substr(start,split==std::string::npos?split:split-start),f,0);
            if(split==std::string::npos)break;
            add("→",arrowFace,4);start=split+strlen("→");
        }
        int w=std::nearbyint(width)+3,offset=w>room?int(uint64_t(frameTime-at)*44/1000%(w+32)):0;
        for(int copy=0;copy<(w>room?2:1);++copy){
            float pos=x-offset+copy*(w+32);
            for(auto &r:runs){label(p,*r.face,r.text.c_str(),pos,62+r.top,ink,x,x+room);pos+=measure(*r.face,r.text.c_str());}
        }
        return;
    }
    int w=extra?int(std::nearbyint(measure(f,s.c_str())))+extra:int(std::ceil(measure(f,s.c_str())));
    int offset=w>room?int(uint64_t(frameTime-at)*44/1000%(w+32)):0;
    label(p,f,s.c_str(),x-offset,baseline,ink,x,x+room);if(w>room)label(p,f,s.c_str(),x-offset+w+32,baseline,ink,x,x+room);
}
void navigation(Painter p,const HudState&s,bool streets){
    auto tr = [](const char *ru, const char *en) { return framePrefs.english ? en : ru; };
    if(s.doors){oldTitle.clear();oldStreet.clear();int k=s.doors&63;bodyCache.draw(p,body,k,233-body[k].width/2,148);return;}
    auto &n=s.nav;if(!n.visible){oldTitle.clear();oldStreet.clear();label(p,a18,tr("НАВИГАЦИЯ","NAVIGATION"),155,245+a18.asc,0x4f606b);label(p,a14,tr("Нет данных о маршруте BAP","No BAP route data"),155,268+a14.asc,0x78838a);return;}
    int m=n.maneuver;bool ring=n.hasManeuver&&(m==21||m==22||m==26||m==27||m==29);
    int d=!n.hasManeuver?-1:m==25||m==31?n.bearing<=128?7:8:n.bearing==255?-1:directionIndex(n.bearing);
    const char *titles[]={tr("ПРЯМО","STRAIGHT"),tr("ЛЕВЕЕ","BEAR LEFT"),tr("ПОВОРОТ НАЛЕВО","TURN LEFT"),tr("КРУТО НАЛЕВО","SHARP LEFT"),tr("ПРАВЕЕ","BEAR RIGHT"),tr("ПОВОРОТ НАПРАВО","TURN RIGHT"),tr("КРУТО НАПРАВО","SHARP RIGHT"),tr("РАЗВОРОТ НАЛЕВО","U-TURN LEFT"),tr("РАЗВОРОТ НАПРАВО","U-TURN RIGHT")};
    std::string title=m==31?tr("ВПЕРЕДИ РАЗВОРОТ","U-TURN AHEAD"):d<0?(n.hasManeuver?tr("МАНЁВР","MANEUVER"):tr("НАВИГАЦИЯ","NAVIGATION")):titles[d];
    if(ring)title=m==29?tr("ВПЕРЕДИ КРУГ","ROUNDABOUT AHEAD"):m==26||m==27?tr("СЪЕЗД С КРУГА","EXIT ROUNDABOUT"):tr("КРУГОВОЕ ДВИЖЕНИЕ","ROUNDABOUT");
    if(streets&&*n.nextStreet){title=shortStreet(n.nextStreet);if(*n.signpost)title+=" → "+shortStreet(n.signpost);}
    marquee(p,title,oldTitle,titleAt,n23b,72,62+textTop(n23b,title.c_str()),306,0xdee9ed,3);
    int x=72;if(n.hasDistance){const char *units[]={tr("м","m"),tr("км","km"),"yd","ft","mi","¼mi"};char dist[32];auto u=n.unit<6?units[n.unit]:"";
        if(!n.unit&&n.distance>=10000)snprintf(dist,sizeof(dist),tr("%.1f км","%.1f km"),n.distance/10000.);
        else if(n.distance%10&&n.distance<1000)snprintf(dist,sizeof(dist),"%.1f %s",n.distance/10.,u);
        else snprintf(dist,sizeof(dist),"%.0f %s",n.distance/10.,u);middle(p,a32,dist,x,122);x+=std::nearbyint(measure(a32,dist))+17;}
    if(d>=0||ring){if(n.hasDistance){p.rect(x,106,1,33,0xe0e3e6);x+=16;}
        if(ring){auto art=m==29?ringAhead:m==22||m==27?ring22:ring21;cueCache.draw(p,art,m==29?0:n.bearing,x,99);x+=54;}
        else{p.asset(hudArt::cue[d],x,99);x+=hudArt::cue[d].image->header.w+10;}}
    marquee(p,streets?shortStreet(n.currentStreet):"",oldStreet,streetAt,a17,x,122+(a17.asc-a17.desc+1)/2,448-x,0xa9bbc3,0);
    if(n.hasDistance&&n.progress<=100){p.rect(73,154,175,5,0x223b41,2);int w=std::nearbyint(174*n.progress/100.);if(w)p.rect(73,154,1+w,5,cyan,2);}
    p.asset({navigationRoad(n,d,ring,asphalt),0,0},0,169);
    if(n.laneCount){char diag[64];snprintf(diag,sizeof(diag),tr("ПОЛОСЫ: %u","LANES: %u"),unsigned(n.laneCount));
        if(n.laneSource)snprintf(diag+strlen(diag),sizeof(diag)-strlen(diag)," • BAP 0x%02X",n.laneSource);label(p,a11,diag,31,388+a11.asc,0x687780);}
    else label(p,a12,tr("ПОЛОСЫ: НЕТ ДАННЫХ BAP","LANES: NO BAP DATA"),30,385+a12.asc,0x687780);
}
void telemetry(Painter p,const HudState&s){
    p.rect(24,401,1233,1,0xc0c3c7);const char *names[]={"RPM","OIL","COOLANT",hudConfig::isMqb?"BOOST":"TORQUE","LOAD"};
    const int step = s.rpm < 1000 ? 50 : 100;
    const int displayRpm = s.rpm < 0 ? s.rpm : (s.rpm + step/2) / step * step;
    int vals[]={displayRpm,s.oil,s.coolant,hudConfig::isMqb?s.boostCbar:s.torque,s.load};
    for(int i=0;i<5;++i){int start=24+std::nearbyint(i*1232/5.),end=24+std::nearbyint((i+1)*1232/5.);
        std::string name=names[i];char amount[32];const char *u="";
        if(vals[i]==-9999)strcpy(amount,"--");else if(i==3){u=hudConfig::isMqb?"bar":"Nm";
            if(hudConfig::isMqb)snprintf(amount,sizeof(amount),"%.2f",vals[i]/100.);else snprintf(amount,sizeof(amount),"%d",vals[i]);}
        else if(i==4&&s.loadTenths>=0)snprintf(amount,sizeof(amount),"%.1f%%",s.loadTenths/10.);
        else snprintf(amount,sizeof(amount),"%d%s",vals[i],i==1||i==2?"°C":i==4?"%":"");
        float uw=*u?4+measure(a19,u):0;const Face *lf=&a17,*vf=&a29;
        auto total=[&](){return 42+measure(*lf,name.c_str())+(name.empty()?0:10)+measure(*vf,amount)+uw;};int room=end-start-16;
        if(total()>room){lf=&a15;vf=&a27;}if(total()>room)vf=&a23;
        while(!name.empty()&&total()>room)name.pop_back();float x=start+std::nearbyint((end-start-total())/2);
        p.asset(hudArt::telemetry[i==3&&hudConfig::isMqb?0:i],x,424);x+=42;
        middle(p,*lf,name.c_str(),x,442);x+=measure(*lf,name.c_str())+(name.empty()?0:10);middle(p,*vf,amount,x,442);
        if(*u)middle(p,a19,u,x+measure(*vf,amount)+4,444);if(i<4)p.rect(end,424,1,38,0xa9adb1);}
}
