import itertools, board4 as b
M = 0.25
boxes = []
for ref, pkg, (cx, cy), rot, *_ in b.PARTS:
    xs=[];ys=[]
    for r,p,x,y,wx,wy,n in b.pads():
        if r==ref: xs+= [x-wx/2,x+wx/2]; ys+=[y-wy/2,y+wy/2]
    bw,bh=b.BODY[pkg]
    if rot%180: bw,bh=bh,bw
    xs+=[cx-bw/2,cx+bw/2]; ys+=[cy-bh/2,cy+bh/2]
    boxes.append((ref,min(xs),min(ys),max(xs),max(ys)))
for name,(x,y),n,l in b.THS: boxes.append((name,x-.9,y-.9,x+.9,y+.9))
bad=0
for a,c in itertools.combinations(boxes,2):
    if a[1]-M<c[3] and c[1]-M<a[3] and a[2]-M<c[4] and c[2]-M<a[4]: print("overlap",a[0],c[0]); bad+=1
for a in boxes:
    if a[1]<0.3 or a[2]<0.3 or a[3]>b.W-0.3 or a[4]>b.H-0.3: print("edge",a[0]); bad+=1
print("overlaps:",bad)
