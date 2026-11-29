#include "HudView.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>
#include <vector>
int main(int argc,char **argv){
    if(argc!=2)return 2;
    std::filesystem::path folder=argv[1];std::filesystem::create_directories(folder);
    std::vector<lv_color_t> pixels(1280*480);if(!hudViewBegin(pixels.data()))return 1;
    for(int i=0;i<15;++i){
        HudState s;PreferencesHud prefs{};prefs.street=true;
        s.speed=94;s.accStatus=3;s.accSpeed=100;s.accIndex=392;s.primarySign=80;
        s.rpm=1581;s.oil=65;s.coolant=88;s.torque=91;s.load=80;s.loadTenths=796;s.laneLeft=s.laneRight=2;
        Navigation &n=s.nav;n.visible=n.hasManeuver=n.hasDistance=true;n.distance=21;n.unit=1;n.progress=72;n.maneuver=4;n.bearing=224;
        n.laneCount=4;n.laneSource=24;for(int j=0;j<3;++j)n.lanes[j]={1,false,0};n.lanes[3]={16,true,4};
        strcpy(n.nextStreet,"Съезд ш. А130 Калужское");strcpy(n.currentStreet,"Калужское шоссе");
        if(i>=1&&i<=3){n.maneuver=i==1?21:i==2?22:29;n.bearing=64;n.sideCount=2;n.sides[0]=0;n.sides[1]=192;}
        if(i==4){n.maneuver=25;n.bearing=64;s.right=s.brake=s.reverse=true;s.laneLeft=s.laneRight=0;s.steer=68;}
        if(i==5){s.doors=35;s.cameraDistance=300;s.cameraLimit=80;s.sideLeft=true;s.hazard=true;}
        if(i==6){n.laneCount=0;n.bearing=64;n.distance=120;n.unit=0;s.speed=148;s.secondarySign=100;}
        if(i==7){n.visible=false;s.accStatus=2;s.accIndex=0;s.speed=-1;s.laneLeft=0;s.laneRight=1;}
        if(i==8){n.laneCount=0;n.bearing=0;s.primarySign=-1;s.accStatus=4;s.accDistance=9;}
        if(i==10){
            n.laneCount=8;n.bearing=192;n.distance=2000;n.unit=0;
            for(int j=0;j<8;++j)n.lanes[j]={1,false,0};
            n.lanes[0].hidden=true;n.lanes[6]={33,true,5};n.lanes[7]={32,true,5};
            s.laneLeft=3;s.laneRight=1;s.sideRight=true;
        }
        if(i==11){
            strcpy(n.signpost,"А-107");strcpy(n.nextStreet,"улица Центральная");
            strcpy(n.currentStreet,"набережная Академика Туполева");n.bearing=128;n.maneuver=27;
            s.left=s.right=true;s.cameraDistance=48;s.cameraLimit=37;s.primarySign=-77;
        }
        if(i==12){
            n.laneCount=16;n.bearing=32;n.distance=450;n.unit=0;
            for(int j=0;j<16;++j)n.lanes[j]={1,false,0};
            n.lanes[0]={3,true,1};n.lanes[1]={3,true,1};n.lanes[15]={17,false,4};
        }
        if(i==13){
            n.maneuver=25;n.bearing=192;s.steer=-68;s.laneLeft=s.laneRight=0;
            s.reverse=true;s.brake=true;s.left=true;prefs.amber=true;
        }
        if(i==14){
            n.hasManeuver=false;n.laneCount=0;n.hasDistance=false;n.progress=255;
            s.primarySign=0;s.secondarySign=80;s.accStatus=0;s.accIndex=0;s.speed=0;
            s.rpm=s.oil=s.coolant=s.torque=s.load=-9999;
        }
        hudViewResetAnimation(0);
        if(i==9){
            s.accIndex=1000;hudDraw(s,prefs,0);
            s.accIndex=120;hudDraw(s,prefs,100);hudDraw(s,prefs,200);
        } else if(i==11){
            hudDraw(s,prefs,0);hudDraw(s,prefs,1830);
        } else hudDraw(s,prefs,0);
        char name[50];snprintf(name,sizeof(name),"case%d.rgb",i);
        std::ofstream out(folder/name,std::ios::binary);
        out.write(reinterpret_cast<const char*>(pixels.data()),pixels.size()*sizeof(lv_color_t));
        if(!out)return 3;
    }
}
