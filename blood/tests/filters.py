"""Ask two programs the same questions with every kind of filter, alone and mixed, and compare the whole answers.
filters.py same A HOME_A B HOME_B    each with its own copy of one catalog, ends with 1 when an answer differs. PART=0/4 and PORT=20 split it, MIXES=600 sets how many mixed ones
filters.py time A HOME_A [B HOME_B]  median, worst and processor time of each form, in ms
"""
import sys,subprocess,time,http.client,json,itertools,statistics as st,random,sqlite3,os
from urllib.parse import urlencode
import socket
def serve(exe,home,port):
    with socket.socket() as k: assert k.connect_ex(('127.0.0.1',port)), f'port {port} is taken'
    p=subprocess.Popen([exe,"--home",home,"serve","--no-index","--addr",f"127.0.0.1:{port}"],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    for _ in range(100):
        assert p.poll() is None, f"{exe} ended"
        try: ask(port,"/v1/status"); return p
        except OSError: time.sleep(.05)
def ask(port,path):
    c=http.client.HTTPConnection("127.0.0.1",port,timeout=60); t=time.perf_counter(); c.request("GET",path); r=c.getresponse(); b=r.read(); d=(time.perf_counter()-t)*1e3; c.close(); return r.status,b,d
def url(what,**o): return f"/v1/{what}?"+urlencode({k:v for k,v in o.items() if v!=""})
def spent(p): return sum(int(open(f'/proc/{p.pid}/task/{x}/schedstat').read().split()[0]) for x in os.listdir(f'/proc/{p.pid}/task'))/1e6
mode=sys.argv[1]; side=[(sys.argv[i],sys.argv[i+1],8120+i+int(os.environ.get("PORT","0"))) for i in range(2,len(sys.argv),2)]
db=sqlite3.connect(f"file:{side[0][1]}/catalog.sqlite?mode=ro",uri=True)
packs=[r[0] for r in db.execute("select id from packs where asset_count>0 order by asset_count desc")]
many=[packs[0],packs[len(packs)//4],packs[len(packs)//2],packs[-1]]
# a pack whose things also stand in other packs
shared=[r[0] for r in db.execute("select m.pack_id from pack_assets m join assets a on a.n=m.asset_n where a.pack_id!=m.pack_id group by 1 order by count(*) desc limit 3")]
lic=[r[0] for r in db.execute("select license from packs where license is not null group by 1 order by count(*) desc")]
P=[]
try:
  for x in side: P.append(serve(*x))
  if mode=="time":
    Q=["sword","stone wall","tree","coin","fire"]
    forms=[("search",dict(q=1)),("free",dict(q=1,license="free")),("unknown",dict(q=1,license="unknown")),("rarest license",dict(q=1,license=lic[-1])),("free + kind",dict(q=1,license="free",kind="model")),("a big pack",dict(q=1,pack=many[0])),("a pack + free",dict(q=1,pack=many[0],license="free")),("kind",dict(q=1,kind="image")),("format",dict(q=1,format="png")),("triangles",dict(q=1,max_triangles=500)),("width",dict(q=1,min_width=64)),("duration",dict(q=1,max_duration=2)),("no description",dict(q=1,missing="description")),
     ("everything",dict()),("all free",dict(license="free")),("all unknown",dict(license="unknown")),("all rarest",dict(license=lic[-1])),("all free + kind",dict(license="free",kind="model")),("all free, by size",dict(license="free",sort="size")),("all in a pack",dict(pack=many[0])),("all of a format",dict(format="png")),("all without a description",dict(missing="description")),("all free, page 200",dict(license="free",offset=10000,limit=200))]
    rows=[("assets",n,f) for n,f in forms]+[("counts",n,f) for n,f in forms if n in("search","free","everything","all free","all unknown")]+[("packs",n,f) for n,f in forms if n in("search","free","all free")]
    for what,n,f in rows:
        line=f"{what:7}{n:27}"
        for (_,_,port),p in zip(side,P):
            l=[]; g=[]
            for r in range(3):
                for q in (Q if "q" in f else [""]): z=spent(p); l.append(ask(port,url(what,**{**f,"q":q}))[2]); g.append(spent(p)-z)
            line+=f" |{st.median(l):8.1f}{max(l):8.1f}{st.median(g):8.1f}"
        print(line,flush=True)
  else:
    r=random.Random(5); opts=dict(license=["free","cc0","unknown","CC-BY","mit","100%","nothing like it",*lic],pack=many+shared+["none"],kind=["model","image","audio","music","font","video"],format=["png","glb","fbx","wav"],max_triangles=["500"],min_triangles=["1000"],min_width=["64"],max_width=["32"],min_duration=["1"],max_duration=["2"],missing=["description","tags"],sort=["name","added","size","triangles","duration","relevance"],offset=["3","50","5000"],limit=["1","200"])
    Q=["","sword","stone wall","wooden chest","golden coin","tree","a","UI panel fantasy","zzqq","fire ball red","\"","cc0"]
    asks=[(w,dict(q=q,**{k:v})) for w in("assets","packs","counts") for q in Q[:9] for k in opts for v in opts[k]]
    for _ in range(int(os.environ.get("MIXES","600"))):
        ks=r.sample(list(opts),r.randint(2,5)); asks.append((r.choice(["assets","assets","packs","counts"]),dict(q=r.choice(Q),**{k:r.choice(opts[k]) for k in ks})))
    asks=[(w,o) for w,o in asks if not(w=="packs" and o.get("sort") in("triangles","duration"))]
    part,of=map(int,os.environ.get("PART","0/1").split("/")); asks=asks[part::of]; bad=0; found=0; kinds={}
    for w,o in asks:
        a,b=(ask(s[2],url(w,**o)) for s in side); found+=b[0]==200 and len(b[1])>120
        if a[:2]!=b[:2]:
            bad+=1
            if bad<9: print("DIFFERS",w,{k:(v if k!="pack" else "…") for k,v in o.items()},a[0],b[0],len(a[1]),len(b[1]))
    print(f"part {part}/{of}: {len(asks)} questions, {found} with something found, {bad} differ"); sys.exit(bad>0)
finally:
  for p in P: p.terminate(); p.wait()
