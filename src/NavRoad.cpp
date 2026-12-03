#include "NavRoad.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <vector>
namespace {
#include "PillowRaster.h"
constexpr int W=467,H=180,OH=218,SW=934,SH=360;
constexpr float pi=3.141592653589793f;
using Bytes=std::vector<uint8_t>;
struct P {float x,y;};
P operator+(P a,P b){return {a.x+b.x,a.y+b.y};}
P operator-(P a,P b){return {a.x-b.x,a.y-b.y};}
P operator*(P a,float b){return {a.x*b,a.y*b};}
using Path=std::vector<P>;
float len(P p){return std::hypot(p.x,p.y);}
float unit(float x){return std::clamp(x,0.f,1.f);}
float ease(float t){return t*t*(3-2*t);}
int ri(float x){return int(std::nearbyint(x));}
P normal(const Path&p,int i){P d=p[std::min(int(p.size())-1,i+1)]-p[std::max(i-1,0)];float l=len(d);return l?P{-d.y/l,d.x/l}:P{1,0};}
struct HorizontalFit {
    float scale = 1.f, offset = 0.f;
    float x(float value) const { return value * scale + offset; }
};

struct Mask {
    HorizontalFit fit;
    Bytes data=Bytes(SW*SH);
    void poly(const Path &p,int ink=255){
        std::vector<Edge> edges(p.size());int n=0;
        for(size_t i=0;i<p.size();++i){
            P a=p[i],b=p[(i+1)%p.size()];int x=ri(2*fit.x(a.x)),y=ri(2*a.y),xx=ri(2*fit.x(b.x)),yy=ri(2*b.y);
            if(i+1==p.size() && x==xx && y==yy)break;
            if(i&&n&&y==yy&&y==ri(p[i-1].y*2)){
                int px=ri(2*fit.x(p[i-1].x));
                if(xx>x&&x>px){edges[n-1].xmax=xx;continue;}
                if(xx<x&&x<px){edges[n-1].xmin=xx;continue;}
            }
            add_edge(&edges[n++],x,y,xx,yy);
        }
        Surface im{SW,SH,data.data()};polygon8(&im,n,edges.data(),ink,0);
    }
    void line(P a,P b,float width,int ink){
        int x=ri(2*a.x),y=ri(2*a.y),xx=ri(2*b.x),yy=ri(2*b.y),dx=xx-x,dy=yy-y;
        double l=std::hypot(dx,dy);if(!l){Surface im{SW,SH,data.data()};int mapped=ri(2*fit.x(a.x));hline8(&im,mapped,y,mapped,ink);return;}
        double h=(width*2-1)/2,max=ROUND_UP(h)/l,min=ROUND_DOWN(h)/l;
        P shift={-.5f*ROUND_DOWN(min*dy),.5f*ROUND_DOWN(max*dx)};
        P other={.5f*ROUND_DOWN(max*dy),-.5f*ROUND_DOWN(min*dx)};
        a={x*.5f,y*.5f};b={xx*.5f,yy*.5f};poly({a+shift,b+shift,b+other,a+other},ink);
    }
};
struct Layers {Mask bed,lines,fill,visible;};
struct Section {P c;float h;P n;};
using Strip=std::vector<Section>;
float half(int count,float d){return std::min(36.f,216.f/count)*(.028f+.972f*std::pow(std::max(0.f,d),1.12f));}
float laneX(float i,int count,float d){return 234+(2*i-count)*half(count,d);}
const int heading[]={0,-45,-90,-135,45,90,135};
const float offsets[]={0,-.51f,-.84f,-1,.51f,.84f,1};
int side(int d){return d==0?0:d<=3?-1:1;}
P turn(float x,float y,float rise,int h,float bend,float t){
    float scale=OH/float(H),a=h*pi/180,reach=rise*scale*(.28f+.95f*bend);
    if(std::cos(a)>1e-5f)reach=std::min(reach,(y-rise-6)*scale/std::cos(a));
    float sweep=t*t*(2-t);
    return {x+std::sin(a)*reach*sweep,y-rise*(1-std::pow(1-t,3.f))-std::cos(a)*reach*sweep/scale};
}
Strip approach(int index,int count,float junction){
    Strip s;for(int i=0;i<=32;++i){float d=1-(1-junction)*i/32;
        s.push_back({{laneX(index+.5f,count,d),175*d},half(count,d),{1,0}});}return s;
}
void band(Mask&m,const Strip&s,float f=1){
    Path p;for(auto v:s)p.push_back(v.c-v.n*(v.h*f));
    for(auto i=s.rbegin();i!=s.rend();++i)p.push_back(i->c+i->n*(i->h*f));m.poly(p);
}
void arrow(Mask&m,const Strip&s,float widthScale=1.f,bool continuousTaper=false){
    std::vector<float>d(s.size());for(size_t i=1;i<s.size();++i)d[i]=d[i-1]+len(s[i].c-s[i-1].c);
    int tip=int(s.size())-1;while(tip>2&&(d.back()-d[tip]<14||s[tip].c.y<30||s[tip].h<5.5f*widthScale))--tip;
    int neck=tip-1;while(neck>1&&d[tip]-d[neck]<13)--neck;
    P c=s[neck].c,v=s[tip].c-c;float l=len(v);if(l<.01f)return;P n={-v.y/l,v.x/l};
    const float wing = .86f * std::min(10.f * widthScale, .94f * s[neck].h);
    const float stem = wing * (continuousTaper ? .38f : .50f);
    const float base = s.front().h * .5f;
    const float taperRange = s.front().h - s[neck].h;
    Path p,r;
    for (int i = 0; i < neck; ++i) {
        float halfWidth;
        if (continuousTaper) {
            // Keep the road's perspective and narrow the shaft enough to expose the head.
            const float fraction = taperRange > 0
                ? unit((s[i].h - s[neck].h) / taperRange)
                : 1.f - d[i] / d[neck];
            halfWidth = stem + (base - stem) * std::pow(fraction, 1.15f);
        } else {
            const float k = ease(unit((d[neck] - d[i]) / 24.f));
            halfWidth = stem + (s[i].h * .5f - stem) * k;
        }
        const P z = s[i].n * halfWidth;
        p.push_back(s[i].c - z);
        r.push_back(s[i].c + z);
    }
    p.insert(p.end(),{c-n*stem,c-n*wing,s[tip].c,c+n*wing,c+n*stem});
    p.insert(p.end(),r.rbegin(),r.rend());m.poly(p);
}
void visible(Mask&m,const Strip&s){
    std::vector<float> remaining(s.size());for(int i=int(s.size())-2;i>=0;--i)remaining[i]=remaining[i+1]+len(s[i].c-s[i+1].c);
    for(size_t i=0;i+1<s.size();++i){auto a=s[i],b=s[i+1];float seg=remaining[i]-remaining[i+1];
        int steps=remaining[i+1]<28?std::max(1,ri(seg/1.5f)):1;
        auto snap=[](P p){return P{ri(2*p.x)*.5f,ri(2*p.y)*.5f};};
        P l=snap(a.c-a.n*a.h),r=snap(a.c+a.n*a.h),dl=snap(b.c-b.n*b.h)-l,dr=snap(b.c+b.n*b.h)-r;
        for(int j=0;j<steps;++j){float t=float(j)/steps,u=float(j+1)/steps;
            m.poly({l+dl*t,r+dr*t,r+dr*u,l+dl*u},ri(255*ease(unit((remaining[i]-seg*u-2)/26))));}}
}
void unite(Mask&m,const Mask &other){for(size_t i=0;i<m.data.size();++i)m.data[i]=std::max(m.data[i],other.data[i]);}
void dash(Mask&m,const Strip&s,float a,float b){
    auto edge=[](Section s){return s.c+s.n*s.h;};
    for(int i=ri(a*(s.size()-1));i<ri(b*(s.size()-1));++i)m.line(edge(s[i]),edge(s[i+1]),2,224);
}
void singleRoad(Layers &l, int dir, float bend) {
    if (dir < 0) return;
    constexpr int samples = 65;
    constexpr float widthScale = 2.f;
    Path path;
    path.reserve(samples);
    for (int i = 0; i < samples; ++i) {
        const float t = float(i) / (samples - 1);
        P center = turn(234, 175, 105, heading[dir], bend, t);
        if (!dir) center.y = 175 + (turn(234,175,105,0,bend,1).y - 175) * t;
        path.push_back(center);
    }
    Strip strip;
    strip.reserve(samples);
    float depth = 1.f;
    for (int i = 0; i < samples; ++i) {
        depth = std::clamp((path[i].y - 6.f) / (175.f - 6.f), 0.f, depth);
        const float width = widthScale * (3.f + 39.f * std::pow(depth, dir ? 2.35f : 1.24f));
        strip.push_back({path[i], width, normal(path,i)});
    }
    band(l.bed,strip);
    arrow(l.fill,strip,widthScale,true);
    visible(l.visible,strip);
}

float projectedLaneEdge(float offset, float gradient) {
    return offset * (1.f + .5f * gradient * offset);
}

void network(Layers &l,const Navigation &nav,int dir,float bend) {
    const int count = nav.laneCount;
    if (!count) {
        singleRoad(l,dir,bend);
        return;
    }
    struct Exit{int lane,course;};std::vector<Exit> groups[3];int chosen[16];
    for(int i=0;i<count;++i){auto lane=nav.lanes[i];chosen[i]=2;
        if(lane.hidden||!lane.directions){groups[1].push_back({i,0});continue;}
        bool done[3]{};int ns=0,last=0;
        auto add=[&](int d){if(d>6||!(lane.directions&(1<<d)))return;int s=side(d);if(done[s+1])return;
            groups[s+1].push_back({i,d});done[s+1]=true;++ns;last=s;};
        add(lane.primary);for(int k=0;k<lane.courseCount;++k)add(lane.order[k]);for(int d=0;d<7;++d)add(d);
        if(lane.recommended)chosen[i]=lane.primary<7?side(lane.primary):dir>=0&&(lane.directions&(1<<dir))?side(dir):ns==1?last:3;
    }
    const float junction = groups[0].empty() && groups[2].empty() ? .56f : .47f + .13f * bend;
    const float y0 = junction * 175.f;
    const float near = half(count,junction);
    const float far = half(count,0);
    auto visit = [&](auto paint) {
        constexpr int samples = 49;
        for (int i = 0; i < count; ++i)
            paint(approach(i,count,junction), true, i+1<count, chosen[i]!=2);
        for (int g = 0; g < 3; ++g) {
            const auto &group = groups[g];
            if (group.empty()) continue;
            float mid = 0;
            for (auto exit : group) mid += exit.lane + .5f;
            mid /= group.size();
            const int h = heading[dir>=0 && side(dir)==g-1 ? dir : group[group.size()/2].course];
            const float angle = h*pi/180.f;
            const float x0 = laneX(mid,count,junction);
            const float span = 2*near*std::max(mid-group.front().lane, group.back().lane+1-mid);
            Section axis[samples];
            float blend[samples], gradient[samples];
            float depth = y0;
            for (int j = 0; j < samples; ++j) {
                const float t = float(j)/(samples-1);
                const float k = ease(t);
                P center = g==1 ? P{x0,y0*(1-t)} : turn(x0,y0,.60f*y0,h,bend,t);
                // Use screen depth for perspective, including the nearly horizontal exit.
                depth = std::clamp(center.y,0.f,depth);
                const float width = half(count,depth/175.f);
                const float perspective = laneX(mid,count,depth/175.f)-x0;
                center.x += g==1 ? perspective : perspective*(1-k);
                const P n{std::cos(angle*k),std::sin(angle*k)};
                axis[j] = {center,width,n};
                blend[j] = k;
                const float slope = depth>0 ? 1.12f*(width-far)/(depth*width) : 0;
                gradient[j] = n.y*std::min(slope,.5f/span);
            }
            for (size_t rank = 0; rank < group.size(); ++rank) {
                Strip strip;
                strip.reserve(samples);
                const int i = group[rank].lane;
                for (int j = 0; j < samples; ++j) {
                    const auto &section = axis[j];
                    const float k = blend[j];
                    const float offset = 2*section.h*((i+.5f-mid)*(1-k)+(rank+.5f-group.size()*.5f)*k);
                    const float left = projectedLaneEdge(offset-section.h,gradient[j]);
                    const float right = projectedLaneEdge(offset+section.h,gradient[j]);
                    strip.push_back({section.c+section.n*(.5f*(left+right)),.5f*(right-left),section.n});
                }
                paint(strip,false,rank+1<group.size(),chosen[i]==g-1);
            }
        }
    };
    float left = W, right = 0;
    visit([&](const Strip &strip, bool, bool, bool) {
        for (const auto &section : strip) {
            const float extent = std::abs(section.n.x)*section.h;
            left = std::min(left,section.c.x-extent);
            right = std::max(right,section.c.x+extent);
        }
    });
    if (right>left) {
        constexpr float leftLimit = 15, rightLimit = 452, center = 234;
        const float scale = std::min(2.f,(rightLimit-leftLimit)/(right-left));
        const float offset = std::max(leftLimit-scale*left,std::min(rightLimit-scale*right,center*(1-scale)));
        l.bed.fit = l.lines.fit = l.fill.fit = l.visible.fit = {scale,offset};
    }
    visit([&](const Strip &strip, bool approach, bool divider, bool selected) {
        band(l.bed,strip);
        if (approach) {
            band(l.visible,strip);
            if (divider) {
                dash(l.lines,strip,.04f,.30f);
                dash(l.lines,strip,.53f,.72f);
                dash(l.lines,strip,.88f,1);
            }
            if (selected) band(l.fill,strip,.5f);
        } else {
            Mask branch;
            branch.fit = l.visible.fit;
            visible(branch,strip);
            unite(l.visible,branch);
            if (divider) {
                dash(l.lines,strip,.14f,.27f);
                dash(l.lines,strip,.43f,.54f);
                dash(l.lines,strip,.69f,.79f);
                dash(l.lines,strip,.90f,.96f);
            }
            if (selected) arrow(l.fill,strip);
        }
    });
}
void uturn(Layers&l,const Navigation&nav,int dir,float bend){
    int count=0;float origin=0;for(int i=0;i<nav.laneCount;++i)if(!nav.lanes[i].hidden&&nav.lanes[i].recommended){origin+=i;++count;}
    if(count)origin=origin/count+.5f-nav.laneCount*.5f;
    float shift=origin*std::min(72.f,432.f/std::max(1,int(nav.laneCount))),zoom=.87f+.13f*bend;
    Path ground,path;for(int i=0;i<=40;++i)ground.push_back({-46,-.24f+2.34f*i/40});
    for(int i=1;i<=72;++i)ground.push_back({-46*std::cos(pi*i/72),2.1f+.82f*std::sin(pi*i/72)});
    for(int i=1;i<=64;++i)ground.push_back({46,2.1f-2.34f*i/64});
    for(auto v:ground){float k=zoom/(1+.48f*v.y);path.push_back({234+(shift+(dir==7?-v.x:v.x))*k,180-122*v.y*k});}
    Strip s;for(size_t i=0;i<path.size();++i)s.push_back({path[i],22*zoom/(1+.48f*ground[i].y),normal(path,i)});
    for(int i=0;i<nav.laneCount;++i)band(l.bed,approach(i,nav.laneCount,.52f));
    band(l.bed,s);s.resize(158);arrow(l.fill,s);l.visible.data=l.bed.data;
}
Path cubic(P a,P b,P c,P d){
    Path p;for(int i=0;i<=28;++i){float t=i/28.f,u=1-t;p.push_back(a*(u*u*u)+b*(3*u*u*t)+c*(3*u*t*t)+d*(t*t*t));}return p;
}
void roundabout(Layers&l,const Navigation&nav,float bend){
    int count=0;std::vector<int> selected;for(int i=0;i<nav.laneCount;++i)if(!nav.lanes[i].hidden){if(nav.lanes[i].recommended)selected.push_back(count);++count;}
    float h=std::min(.38f,.20f+.08f*std::max(0,count-1)),outer=1+h,sign=nav.maneuver==22||nav.maneuver==27?-1:1;
    float off=selected.empty()?0:(2.f*selected.front()+1)/count-1,rr=1+sign*off*h,zoom=.90f+.12f*bend,w=std::clamp(.20f*count,.26f,1.15f);
    auto polar=[](float a,float r){return P{-r*std::sin(a),r*std::cos(a)};};
    auto proj=[&](P v){float k=zoom/(1+.24f*v.y);return P{234+112*v.x*k,71-38*v.y*k};};
    auto poly=[&](Mask&m,Path p,int ink=255){for(auto &v:p)v=proj(v);m.poly(p,ink);};
    for(float r:{outer,1-h}){Path p;for(int i=0;i<=160;++i)p.push_back(polar(2*pi*i/160,r));poly(l.bed,p,r==outer?255:0);}
    l.visible.data=l.bed.data;
    auto arm=[&](float angle,float end,float near,float far,float fade){P v=polar(angle,1);
        auto rot=[&](P p){return P{p.x*v.x+p.y*v.y,p.x*v.y-p.y*v.x};};
        float a=std::acos(std::clamp(1-(near+.24f)*(near+.24f)/(2*outer*outer),.65f,.96f));P start={outer*std::cos(a),outer*std::sin(a)};
        auto path=cubic(start,start+P{.16f*std::sin(a),-.16f*std::cos(a)},{1.39f,near},{1.56f,near});path.push_back({end,far});
        Path outline;for(auto p:path)outline.push_back(rot(p));for(auto i=path.rbegin();i!=path.rend();++i)outline.push_back(rot({i->x,-i->y}));
        poly(l.bed,outline);Mask m;poly(m,outline);
        if(fade>0){Mask grad;std::fill(grad.data.begin(),grad.data.end(),255);
            for(int i=0;i<80;++i){float a=fade+(end-fade)*i/80,b=fade+(end-fade)*(i+1)/80;
                poly(grad,{rot({a,-2}),rot({b,-2}),rot({b,2}),rot({a,2})},ri(255*(1-ease(i/79.f))));}
            for(size_t i=0;i<m.data.size();++i)m.data[i]=std::min(m.data[i],grad.data[i]);}
        unite(l.visible,m);
    };
    arm(pi,2.2f,w*.7f,w,0);float bearing=nav.bearing*2*pi/256;bool ahead=nav.maneuver==29;
    for(int i=0;i<nav.sideCount;++i)if(nav.sides[i]!=128&&(ahead||nav.sides[i]!=nav.bearing))arm(nav.sides[i]*2*pi/256,2.06f,.16f,.18f,1.54f);
    if(ahead){float n=off*w,f=n*.7f;poly(l.fill,{{n-.13f,-2.2f},{n+.13f,-2.2f},{f+.08f,-1},{f-.08f,-1}});}
    else{
        float sweep=std::fmod(sign*(bearing-pi)+2*pi,2*pi);if(sweep<.00001f)sweep=2*pi;
        P v=polar(bearing,1);float length=1.85f;if(v.y<0)length=std::min(length,75/(-v.y*(38*zoom+.24f*75)));
        length=std::min(length,200/std::max(.01f,112*zoom*std::abs(v.x)-200*.24f*v.y));
        if(nav.bearing!=128)arm(bearing,length+.42f,.19f,.22f,length-.15f);
        float neck=length-.18f,trim=std::min(.40f,sweep*.35f),first=pi+sign*trim,last=pi+sign*(sweep-trim);
        auto tangent=[&](float a,float step){return polar(a,rr)-P{std::cos(a),std::sin(a)}*(step*sign);};
        auto path=cubic({off*w*.75f,-1.56f},{off*w*.66f,-1.12f},tangent(first,-trim*.52f),polar(first,rr));path.insert(path.begin(),{off*w,-2.2f});
        for(int i=1;i<=128;++i)path.push_back(polar(first+(last-first)*i/128,rr));
        float join=std::min(neck,1.43f);auto exit=cubic(path.back(),tangent(last,trim*.52f),polar(bearing,1+(join-1)*.36f),polar(bearing,join));
        path.insert(path.end(),exit.begin()+1,exit.end());if(neck>join)path.push_back(polar(bearing,neck));
        Path a,b;for(size_t i=0;i<path.size();++i){P n=normal(path,i)*(i?std::min(.08f,h/std::max(1,count)*.70f):std::min(.13f,w/std::max(1,count)*.66f));a.push_back(path[i]+n);b.push_back(path[i]-n);}
        a.insert(a.end(),b.rbegin(),b.rend());poly(l.fill,a);
        P n={v.y,-v.x};poly(l.fill,{v*neck+n*.145f,v*(length-.02f),v*neck-n*.145f});
    }
    for(int i=1;i<count;++i){float radius=1-h+2*h*i/count,f=2.f*i/count-1;
        for(int j=0;j<24;++j)for(int k=0;k<6;++k){float a=2*pi*j/24+k*.021f;l.lines.line(proj(polar(a,radius)),proj(polar(a+.021f,radius)),1,165);}
        auto p=[&](float t){return proj({f*w*(.7f+.3f*t),-(.99f+1.21f*t)});};
        // End the approach markings outside the ring, even where the road masks overlap.
        const float outsideRing = (outer + .02f - .99f) / 1.21f;
        for (int j = 0; j < 4; ++j) {
            const float start = std::max(j / 4.f, outsideRing);
            const float end = j / 4.f + .13f;
            if (start < end) l.lines.line(p(start), p(end), 1, 190);
        }
    }
    for(int i:selected){float f=(2.f*i+1)/count-1;l.lines.line(proj({f*w*.94f,-2.05f}),proj({f*w*.79f,-1.63f}),2,240);}
}
Bytes reduce(const Bytes &in){
    static const auto weights=[](){std::vector<float>w(12);float sum=0;
        for(int i=0;i<12;++i){float x=(i-5.5f)*.5f;w[i]=std::sin(pi*x)*std::sin(pi*x/3)/(pi*pi*x*x/3);sum+=w[i];}
        for(auto &v:w)v/=sum;return w;}();
    Bytes temp(W*SH),out(W*H);
    for(int axis=0;axis<2;++axis){int n=axis?H:W,lines=axis?W:SH,stride=axis?W:1;
        for(int j=0;j<lines;++j){const auto *src=(axis?temp.data():in.data())+(axis?j:j*SW);
            auto *dst=(axis?out.data():temp.data())+(axis?j:j*W);
            for(int i=0;i<n;++i){float v=0;for(int k=0;k<12;++k)v+=weights[k]*src[stride*std::clamp(2*i+k-5,0,2*n-1)];
                dst[i*stride]=std::clamp(ri(v),0,255);}}}
    return out;
}
Bytes blur(Bytes data,float sigma){
    float variance=sigma*sigma/3;int r=int((std::sqrt(12*variance+1)-1)/2);
    float frac=(2*r+1)*(r*(r+1)-3*variance)/(6*(variance-(r+1)*(r+1))),norm=1/(2*r+1+2*frac);
    Bytes tmp(data.size());for(int axis=0;axis<2;++axis)for(int pass=0;pass<3;++pass){
        int lines=axis?W:H,n=axis?H:W,stride=axis?W:1;
        for(int j=0;j<lines;++j){int base=axis?j:j*W;
            auto at=[&](int i){return data[base+stride*std::clamp(i,0,n-1)];};
            int sum=0;for(int i=-r;i<=r;++i)sum+=at(i);
            for(int i=0;i<n;++i){tmp[base+i*stride]=ri((sum+frac*(at(i-r-1)+at(i+r+1)))*norm);sum+=at(i+r+1)-at(i-r);}}
        tmp.swap(data);}return data;
}
Bytes rim(const Bytes&mask){
    Bytes out(mask.size());for(int y=0;y<SH;++y)for(int x=0;x<SW;++x){
        int i=y*SW+x;uint8_t val=mask[i];if(!val)continue;
        for(int dy=-2;dy<=2&&val;++dy){int row=std::clamp(y+dy,0,SH-1)*SW;
            for(int dx=-2;dx<=2;++dx)val=std::min(val,mask[row+std::clamp(x+dx,0,SW-1)]);}
        out[i]=mask[i]-val;}return out;
}
struct RGB{uint8_t r,g,b;};
void over(RGB &c,RGB q,int a){auto mix=[&](int m,int n){return uint8_t((m*(255-a)+n*a+127)/255);};c={mix(c.r,q.r),mix(c.g,q.g),mix(c.b,q.b)};}
void cues(std::vector<RGB>&rgb,const Navigation &nav, HorizontalFit fit){
    if(!nav.laneCount)return;
    Mask colors;
    colors.fit = fit;
    for(int i=0;i<nav.laneCount;++i){
        auto lane=nav.lanes[i];if(lane.hidden||!lane.directions)continue;
        auto x=[&](float y){return laneX(i+.5f,nav.laneCount,y/175);};
        P common={x(127),127};int primary=lane.recommended?1:2;
        colors.line({x(149),149},common,2,primary);
        auto branch=[&](int d){
            float o=offsets[d],y=111+6*std::abs(o),cross=half(nav.laneCount,y/175);
            P tip={x(y)+cross*.70f*o,y};int ink=d==lane.primary?primary:3;
            colors.line(common,tip,2,ink);
            P v=tip-common;v=v*(1/len(v));P a=tip-v*5,n=P{-v.y,v.x}*std::min(3.7f,cross*.27f);
            colors.poly({tip,a+n,a-n},ink);
        };
        uint8_t drawn=0;
        for(int j=0;j<lane.courseCount;++j){int d=lane.order[j];if(d!=lane.primary){branch(d);drawn|=1<<d;}}
        for(int d=0;d<7;++d)if(d!=lane.primary&&(lane.directions&(1<<d))&&!(drawn&(1<<d)))branch(d);
        if(lane.primary<7&&(lane.directions&(1<<lane.primary)))branch(lane.primary);
    }
    // Pillow resizes RGBA as premultiplied colour, then converts back to RGBA.
    const uint8_t palette[4][4]={{0,0,0,0},{119,236,250,211},{190,214,226,191},{155,184,197,161}};
    Bytes channels[4],plane(colors.data.size());
    for(int c=0;c<4;++c){
        uint8_t lookup[4];
        for(int j=0;j<4;++j)lookup[j]=c==3?palette[j][3]:(palette[j][c]*palette[j][3]+127)/255;
        for(size_t j=0;j<plane.size();++j)plane[j]=lookup[colors.data[j]];
        channels[c]=reduce(plane);
    }
    for(size_t i=0;i<rgb.size();++i){
        int a=channels[3][i];if(!a)continue;
        auto straight=[&](int c){return uint8_t(std::min(255,channels[c][i]*255/a));};
        over(rgb[i],{straight(0),straight(1),straight(2)},a);
    }
}
void finish(Layers&l,const Navigation&nav,bool circle,const uint8_t *tex,std::vector<uint16_t>&out){
    auto outline=rim(l.bed.data),edge=reduce(rim(l.fill.data));
    for(size_t i=0;i<outline.size();++i){
        int line=outline[i]*l.visible.data[i]/255;
        outline[i]=circle?std::max(line,int(l.lines.data[i])):std::max(outline[i],l.lines.data[i])*l.visible.data[i]/255;
    }
    auto stripes=reduce(outline),bed=reduce(l.visible.data),fill=reduce(l.fill.data);
    auto halo=blur(stripes,7),glow=blur(fill,5),shine=blur(edge,4);
    std::vector<RGB> rgb(W*H);
    for(int y=0;y<H;++y){float depth=float(y)/(H-1);int fade=ri(255*ease(unit((1-depth)/.22f))*ease(unit(depth/.15f)));
        for(int x=0;x<W;++x){int i=y*W+x;
            auto layer=[&](RGB c,int mask,float opacity){over(rgb[i],c,std::min(255,ri((mask*fade/255)*opacity)));};
            layer({tex[3*i],tex[3*i+1],tex[3*i+2]},bed[i],1);
            layer({38,163,191},halo[i],2.6f);layer({206,240,251},stripes[i],1);layer({0,146,181},glow[i],.61f);
            layer({0,143,172},fill[i],.84f);layer({0,216,255},shine[i],2.25f);layer({75,237,255},edge[i],1);}}
    if(!circle)cues(rgb,nav,l.bed.fit);
    out.resize(W*OH);
    for(int y=0;y<OH;++y){float pos=(y+.5f)*H/OH-.5f;int j=int(std::floor(pos));float t=pos-j,t2=t*t,t3=t*t2;
        float w[]={-.5f*t+t2-.5f*t3,1-2.5f*t2+1.5f*t3,.5f*t+2*t2-1.5f*t3,-.5f*t2+.5f*t3};
        for(int x=0;x<W;++x){float r=0,g=0,b=0;for(int k=0;k<4;++k){auto c=rgb[std::clamp(j+k-1,0,H-1)*W+x];r+=w[k]*c.r;g+=w[k]*c.g;b+=w[k]*c.b;}
            out[y*W+x]=((std::clamp(ri(r),0,255)>>3)<<11)|((std::clamp(ri(g),0,255)>>2)<<5)|(std::clamp(ri(b),0,255)>>3);}}
}
float strength(const Navigation &n){
    constexpr float factors[]={.1f,100,.09144f,.03048f,160.9344f,40.2336f};
    if(!n.hasDistance||n.unit>=6)return 0;float d=n.distance*factors[n.unit];
    constexpr float dist[]={0,30,100,200,300,500,800,1200,2000,3000},v[]={1,1,.94f,.82f,.70f,.46f,.24f,.09f,.015f,0};
    for(int i=1;i<10;++i)if(d<=dist[i])return v[i-1]+(v[i]-v[i-1])*ease((d-dist[i-1])/(dist[i]-dist[i-1]));return 0;
}
}
const lv_img_dsc_t *navigationRoad(const Navigation &n,int dir,bool circle,const uint8_t *tex){
    struct Key{int d,step;uint8_t count,main,bearing,sideCount;Lane lanes[16];uint8_t sides[16];};
    Key k{};k.d=dir;k.count=n.laneCount;std::copy_n(n.lanes,k.count,k.lanes);
    if(circle){k.main=n.maneuver;k.bearing=n.bearing;k.sideCount=n.sideCount;std::copy_n(n.sides,k.sideCount,k.sides);}
    int steps=circle||dir>=7?16:128;bool turning=circle||dir>=7||(!n.laneCount&&dir>0);
    for(int i=0;i<n.laneCount;++i)turning|=!n.lanes[i].hidden&&(n.lanes[i].directions&126);
    k.step=turning?ri(strength(n)*steps):0;
    static Key last{};static lv_img_dsc_t image{};static std::vector<uint16_t> pixels;
    if(image.data&&!std::memcmp(&k,&last,sizeof(k)))return &image;
    Layers l;float bend=float(k.step)/steps;
    if(circle)roundabout(l,n,bend);else if(dir>=7)uturn(l,n,dir,bend);else network(l,n,dir,bend);
    finish(l,n,circle,tex,pixels);last=k;image.header.cf=LV_IMG_CF_TRUE_COLOR;image.header.w=W;image.header.h=OH;
    image.data=reinterpret_cast<const uint8_t*>(pixels.data());image.data_size=pixels.size()*2;return &image;
}
