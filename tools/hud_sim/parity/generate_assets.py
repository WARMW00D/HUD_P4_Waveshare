"""Rebuild embedded artwork using the original HUD P4 Simulator v0.2.58 modules.

Requires Pillow 11.1, NumPy and the liblz4 shared library. Generated assets
are already in the Arduino sketch, so this is optional for normal builds.
"""
import argparse
import ctypes.util
import os
from pathlib import Path
from PIL import Image,ImageDraw
import sys,numpy as np
from ctypes import CDLL,create_string_buffer
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("reference", type=Path, help="Python v0.2.58 source folder containing renderer.py")
parser.add_argument("--arial", type=Path, required=True)
parser.add_argument("--arial-bold", type=Path, required=True)
parser.add_argument("--lz4", default=ctypes.util.find_library("lz4") or "liblz4.dll")
parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parents[3] / "src" / "ReferencePixels.h")
args = parser.parse_args()
root = args.reference.resolve()
sys.path.insert(0, str(root))
import renderer as R,nav_road_art as N,radar_art
from vehicle_art import DEFAULT_BODY, body_sprite, rear_sprite, lead_sprite
R.FONT=args.arial.resolve()
R.BOLD=args.arial_bold.resolve()
temp=args.output.with_suffix('.tmp')
f=temp.open('w',encoding='ascii',newline='\n')
lib=CDLL(args.lz4)
def array(name,buf):
 f.write('static const uint8_t '+name+'[]={\n')
 for i in range(0,len(buf),48):f.write(','.join(map(str,buf[i:i+48]))+',\n')
 f.write('};\n')
def raw(im):
 a=np.array(im.convert('RGBA')).astype(np.uint16);rgb=(a[:,:,0]>>3)<<11|(a[:,:,1]>>2)<<5|a[:,:,2]>>3
 return np.stack([rgb&255,rgb>>8,a[:,:,3]],axis=2).astype(np.uint8)
def pack(name,variants,delta=False):
 entries=[];data=bytearray();seen={};previous=[]
 for im in variants:
  a=raw(im);k=len(entries);parent=-1
  if delta and k:parent=(k&(k-1)) if name.startswith(('body','ego')) else k-1 if k%16 else -1
  if name.startswith('sign') and k>1:parent=1
  previous.append(a)
  if parent>=0:a=np.bitwise_xor(a,previous[parent])
  ys,xs=np.nonzero(np.any(a!=0,axis=2));chunk=b''
  if xs.size:
   x,y=int(xs.min()),int(ys.min());w=int(xs.max())-x+1;h=int(ys.max())-y+1
   buf=a[y:y+h,x:x+w].tobytes();ob=create_string_buffer(lib.LZ4_compressBound(len(buf)))
   size=lib.LZ4_compress_HC(buf,ob,len(buf),len(ob),10);assert size
   chunk=ob.raw[:size]
  else:x=y=w=h=0
  if chunk not in seen:seen[chunk]=len(data);data.extend(chunk)
  entries.append((seen[chunk],len(chunk),x,y,w,h,im.width,im.height,parent))
 array(name+'Bytes',data)
 f.write('static const Packed '+name+'[]={\n'+',\n'.join('{'+name+'Bytes+'+str(e[0])+','+','.join(map(str,e[1:]))+'}' for e in entries)+'};\n')
def black(im):
 bg=Image.new('RGB',im.size);bg.paste(im,(0,0),im);return bg
for side in range(2):
 pack('half'+str(side),[black(R._assist_road(l,r)).crop((216 if side else 0,0,433 if side else 216,180)) for l in range(4) for r in range(4)])
pack('accIcon',[R.acc_icon(c) for c in ('#8B939A',R.GREEN,R.WHITE)])
pack('waves',[radar_art.radar_sprite(b or None)[0] for b in [0,*range(220,237)]])
for stage in range(-4,5):pack('ego'+str(stage+4),[rear_sprite(DEFAULT_BODY,bool(k&1),stage/4,bool(k&2),bool(k&4),bool(k&8)) for k in range(16)],True)
pack('body',[body_sprite(DEFAULT_BODY,k) for k in range(64)],True)
for w in range(2):pack('lead'+str(w),[lead_sprite(DEFAULT_BODY,h,bool(w)) for h in range(18,72)])
for r in (24,35,50):pack('sign'+str(r),[R._sign_sprite(str(v) if v else 'end_limit',r) for v in [0,7,*range(5,251,5)]])
pack('rawSign',[R._sign_sprite(f'raw:{v}',50) for v in range(31,256)],True)
pack('cameraSign',[R._sign_sprite(str(v),24) for v in range(1,256)],True)
for m in (21,22):pack('ring'+str(m),[R.roundabout_arrow(m,b) for b in range(256)],True)
pack('ringAhead',[R.roundabout_arrow(29,0)])
tex=np.array(N._materials()[0].convert('RGB'));array('asphalt',tex.tobytes())
chars=''.join(chr(c) for c in range(32,127))+'°¼Ёё—→•'+''.join(chr(c) for c in range(0x410,0x450));digits=' -0123456789'
def face(name,font,letters,stroke=0):
 data=bytearray();rows=[];letters=sorted(set(letters))
 for ch in letters:
  l,t,r,b=font.getbbox(ch,anchor='ls',stroke_width=stroke);im=Image.new('L',(max(1,r-l),max(1,b-t)))
  ImageDraw.Draw(im).text((-l,-t),ch,font=font,fill=255,anchor='ls',stroke_width=stroke)
  rows.append((ord(ch),len(data),l,t,*im.size,round(font.getlength(ch)*64)))
  data.extend(im.tobytes())
 array(name+'Data',data)
 f.write('static const Glyph '+name+'Glyph[]={'+','.join('{'+','.join(map(str,row))+'}' for row in rows)+'};\n')
 kerning=[]
 if len(letters)>1:
  # Only pairs with pair positioning need a table entry.
  for a in letters:
   for b in letters:
    k=round(64*(font.getlength(a+b)-font.getlength(a)-font.getlength(b)))
    if k:kerning.append(((ord(a)<<16)|ord(b),k))
 f.write('static const Pair '+name+'Pairs[]={'+','.join('{'+str(k)+','+str(v)+'}' for k,v in kerning)+(', ' if kerning else '')+'{0,0}};\n')
 asc,desc=font.getmetrics();f.write(f'static const Face {name}={{{name}Data,{name}Glyph,{len(rows)},{asc},{desc},{name}Pairs,{len(kerning)}}};\n')
for n,ch,b in [(23,chars,True),(23,'ACCkm/h',False),(37,digits,True),(27,'km/h',False),(30,digits+'m—',True),(19,'km/h',False),(140,digits,False),(134,digits,False)]:
 face('n'+str(n)+('b' if b else ''),R.display_font(n,b),ch,2 if n>=130 else 0)
for n,ch,b in [(32,'0123456789 .мкydfti¼',False),(17,chars,False),(15,'RPMOILCOOLANTQUBSEG',False),(29,digits+'°C.%',False),(27,digits+'°C.%',False),(23,digits+'°C.%',False),(19,'Nmbar',False),(11,'ПОЛСЫ: •BAP0x123456789DEF',False),(12,'ПОЛСЫ: НЕТДАНЫХBAP',False),(14,'Нет данных о маршруте BAP',False),(18,'НАВИГЦЯ',True),(37,digits,True)]:
 face('a'+str(n),R.font(n,b),ch)
face('arrowFace',R.font(23),'→')

f.close()
os.replace(temp,args.output)
