# minimal TrueType reader: cmap (format 4), loca, glyf (simple glyphs), hmtx -> SVG path data
import struct
class Font:
    def __init__(s, path):
        d=s.d=open(path,'rb').read()
        n=struct.unpack('>H',d[4:6])[0]; s.t={}
        for i in range(n):
            tag,_,off,ln=struct.unpack('>4sIII',d[12+16*i:28+16*i]); s.t[tag.decode()]=(off,ln)
        h=s.t['head'][0]; s.upem=struct.unpack('>H',d[h+18:h+20])[0]; s.locfmt=struct.unpack('>h',d[h+50:h+52])[0]
        m=s.t['maxp'][0]; s.ng=struct.unpack('>H',d[m+4:m+6])[0]
        hh=s.t['hhea'][0]; s.nhm=struct.unpack('>H',d[hh+34:hh+36])[0]
        s.cmap=s._cmap()
    def _cmap(s):
        d=s.d; c=s.t['cmap'][0]; n=struct.unpack('>H',d[c+2:c+4])[0]
        for i in range(n):
            pid,eid,off=struct.unpack('>HHI',d[c+4+8*i:c+12+8*i]); o=c+off
            if struct.unpack('>H',d[o:o+2])[0]==4:
                segx2=struct.unpack('>H',d[o+6:o+8])[0]; seg=segx2//2
                ends=struct.unpack(f'>{seg}H',d[o+14:o+14+segx2]); p=o+16+segx2
                starts=struct.unpack(f'>{seg}H',d[p:p+segx2]); p+=segx2
                deltas=struct.unpack(f'>{seg}h',d[p:p+segx2]); p+=segx2; ro=p
                ranges=struct.unpack(f'>{seg}H',d[p:p+segx2]); m={}
                for k in range(seg):
                    for ch in range(starts[k],ends[k]+1):
                        if ch==0xFFFF: continue
                        if ranges[k]==0: g=(ch+deltas[k])&0xFFFF
                        else:
                            a=ro+2*k+ranges[k]+2*(ch-starts[k]); g=struct.unpack('>H',d[a:a+2])[0]
                            if g: g=(g+deltas[k])&0xFFFF
                        m[ch]=g
                return m
    def adv(s,g):
        h=s.t['hmtx'][0]; i=min(g,s.nhm-1); return struct.unpack('>H',s.d[h+4*i:h+4*i+2])[0]
    def contours(s,g):
        d=s.d; l=s.t['loca'][0]
        if s.locfmt==0: a,b=[2*x for x in struct.unpack('>HH',d[l+2*g:l+2*g+4])]
        else: a,b=struct.unpack('>II',d[l+4*g:l+4*g+8])
        if a==b: return []
        o=s.t['glyf'][0]+a; nc=struct.unpack('>h',d[o:o+2])[0]
        assert nc>=0, 'composite glyph'
        ends=struct.unpack(f'>{nc}H',d[o+10:o+10+2*nc]); p=o+10+2*nc
        il=struct.unpack('>H',d[p:p+2])[0]; p+=2+il; npt=ends[-1]+1; fl=[]
        while len(fl)<npt:
            f=d[p]; p+=1; fl.append(f)
            if f&8: r=d[p]; p+=1; fl+= [f]*r
        def coords(short,same):
            v=0; out=[]
            nonlocal p
            for f in fl:
                if f&short: dv=d[p]; p+=1; v+= dv if f&same else -dv
                elif not f&same: v+=struct.unpack('>h',d[p:p+2])[0]; p+=2
                out.append(v)
            return out
        xs=coords(2,16); ys=coords(4,32); cs=[]; st=0
        for e in ends: cs.append([(xs[i],ys[i],fl[i]&1) for i in range(st,e+1)]); st=e+1
        return cs
def text_path(font, text, x0, base, height, track=0.0):
    """path data for text: cap height scaled to 'height', baseline y=base, starts at x0; returns (d, width)"""
    capg=font.cmap[ord('H')]; cap=max(y for c in font.contours(capg) for _,y,_ in c)
    k=height/cap; x=0; parts=[]
    for ch in text:
        g=font.cmap[ord(ch)]
        for c in font.contours(g):
            pts=c[:]
            if not pts[0][2]:
                pts=pts[1:]+pts[:1] if pts[-1][2] else pts
            P=lambda q:(x0+(x+q[0])*k, base-q[1]*k)
            seq=[]
            n=len(pts); start=next(i for i in range(n) if pts[i][2]); pts=pts[start:]+pts[:start]
            sx,sy=P(pts[0]); seq.append(f'M{sx:.2f} {sy:.2f}')
            i=1; prev_off=None
            for q in pts[1:]+[pts[0]]:
                if q[2]:
                    if prev_off: cx,cy=P(prev_off); px,py=P(q); seq.append(f'Q{cx:.2f} {cy:.2f} {px:.2f} {py:.2f}'); prev_off=None
                    else: px,py=P(q); seq.append(f'L{px:.2f} {py:.2f}')
                else:
                    if prev_off:
                        mx=((prev_off[0]+q[0])/2,(prev_off[1]+q[1])/2,1); cx,cy=P(prev_off); px,py=P(mx); seq.append(f'Q{cx:.2f} {cy:.2f} {px:.2f} {py:.2f}')
                    prev_off=q
            if prev_off: cx,cy=P(prev_off); px,py=P(pts[0]); seq.append(f'Q{cx:.2f} {cy:.2f} {px:.2f} {py:.2f}')
            parts.append(' '.join(seq)+' Z')
        x+=font.adv(g)+track*font.upem
    return ' '.join(parts), x*k
