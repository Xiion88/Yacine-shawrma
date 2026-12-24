// Caisse Shawarma +213 — Edition Windows 7 SP1 32-bit (native Win32, x86, XP SP3+)
// Offline POS for iDiPOS Atom D525 / 2GB. No .NET, no Java. GDI+ UI.
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#undef WINVER
#define WINVER 0x0501
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shlobj.h>
#include <objbase.h>
#include <shellapi.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <map>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cmath>
#include <functional>
#include "sqlite/sqlite3.h"
using namespace Gdiplus;
#pragma comment(lib,"gdiplus.lib")

// --- XP compatibility shim -------------------------------------------------
// GetThreadId is Vista+ only, but libgcc's gthr-win32.o (pulled in by
// libstdc++ eh_alloc) references __imp__GetThreadId@4, which made the app
// fail to start on real Windows XP ("Point d'entree introuvable").
// Provide a local XP implementation via NtQueryInformationThread (ntdll,
// present on XP) and define the __imp_ pointer ourselves so no KERNEL32
// import of GetThreadId is emitted. packaging/audit-imports.py guards this.
extern "C" LONG WINAPI NtQueryInformationThread(HANDLE,LONG,PVOID,ULONG,PULONG);
static DWORD WINAPI xpGetThreadId(HANDLE h){
  struct { LONG ExitStatus; PVOID TebBaseAddress;
           struct { HANDLE UniqueProcess; HANDLE UniqueThread; } ClientId;
           ULONG_PTR AffinityMask; LONG Priority; LONG BasePriority; } tbi;
  if(NtQueryInformationThread(h,0,&tbi,sizeof(tbi),NULL)>=0)
    return (DWORD)(ULONG_PTR)tbi.ClientId.UniqueThread;
  return 0;
}
extern "C" {
  __attribute__((used))
  DWORD (WINAPI *xp_imp_GetThreadId)(HANDLE)
#ifdef __i386__
    __asm__("__imp__GetThreadId@4")
#else
    __asm__("__imp_GetThreadId")
#endif
    = &xpGetThreadId;
}
// ---------------------------------------------------------------------------

typedef std::wstring ws;
static HINSTANCE g_hInst;
static HWND g_hwnd=NULL;
static ws g_exeDir, g_dataDir, g_assetsDir;
static ULONG_PTR g_gdip=0;

// ---------- utils ----------
static ws toW(const std::string& s){ if(s.empty()) return L""; int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,NULL,0); ws w(n-1,0); MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,&w[0],n); return w; }
static std::string toU8(const ws& w){ if(w.empty()) return ""; int n=WideCharToMultiByte(CP_UTF8,0,w.c_str(),-1,NULL,0,NULL,NULL); std::string s(n-1,0); WideCharToMultiByte(CP_UTF8,0,w.c_str(),-1,&s[0],n,NULL,NULL); return s; }
static ws fmt(const wchar_t* f,...){ wchar_t b[1024]; va_list ap; va_start(ap,f); _vsnwprintf(b,1023,f,ap); va_end(ap); b[1023]=0; return b; }
static ws trim(ws s){ size_t a=s.find_first_not_of(L" \t\r\n"); if(a==ws::npos) return L""; size_t b=s.find_last_not_of(L" \t\r\n"); return s.substr(a,b-a+1); }
static ws lowerW(ws s){ for(size_t i=0;i<s.size();i++) s[i]=towlower(s[i]); return s; }
static bool containsCI(const ws& h,const ws& n){ return lowerW(h).find(lowerW(n))!=ws::npos; }
static int toInt(const ws& s,int d=0){ wchar_t* e; long v=wcstol(s.c_str(),&e,10); return e==s.c_str()?d:(int)v; }
static double toDbl(const ws& s,double d=0){ ws t=s; for(size_t i=0;i<t.size();i++) if(t[i]==L',') t[i]=L'.'; wchar_t* e; double v=wcstod(t.c_str(),&e); return e==t.c_str()?d:v; }
static ws money(int v){ return fmt(L"%d DA",v); }
static ws todayStr(){ time_t t=time(NULL); struct tm* lt=localtime(&t); return fmt(L"%04d-%02d-%02d",lt->tm_year+1900,lt->tm_mon+1,lt->tm_mday); }
static ws nowStr(){ time_t t=time(NULL); struct tm* lt=localtime(&t); return fmt(L"%04d-%02d-%02d %02d:%02d:%02d",lt->tm_year+1900,lt->tm_mon+1,lt->tm_mday,lt->tm_hour,lt->tm_min,lt->tm_sec); }
static ws dateFr(const ws& iso){ if(iso.size()<10) return iso; return iso.substr(8,2)+L"/"+iso.substr(5,2)+L"/"+iso.substr(0,4); }
static ws esc(const ws& s){ ws o; for(size_t i=0;i<s.size();i++){ wchar_t c=s[i]; if(c==L'\\')o+=L"\\\\"; else if(c==L'\t')o+=L"\\t"; else if(c==L'\n')o+=L"\\n"; else if(c==L'\r'){} else o+=c; } return o; }
static ws unesc(const ws& s){ ws o; for(size_t i=0;i<s.size();i++){ if(s[i]==L'\\'&&i+1<s.size()){ i++; if(s[i]==L't')o+=L'\t'; else if(s[i]==L'n')o+=L'\n'; else o+=s[i]; } else o+=s[i]; } return o; }
static std::vector<ws> splitTab(const ws& s){ std::vector<ws> v; size_t p=0; while(true){ size_t q=s.find(L'\t',p); if(q==ws::npos){ v.push_back(unesc(s.substr(p))); break; } v.push_back(unesc(s.substr(p,q-p))); p=q+1; } return v; }
static bool fileExists(const ws& p){ return GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES; }
static bool ensureDir(const ws& p){ if(fileExists(p)) return true; size_t pos=p.find_last_of(L"\\/"); if(pos!=ws::npos&&pos>2) ensureDir(p.substr(0,pos)); return CreateDirectoryW(p.c_str(),NULL)!=0||fileExists(p); }
static bool writeFileAtomic(const ws& path,const std::string& data){
  ws tmp=path+L".tmp"; FILE* f=_wfopen(tmp.c_str(),L"wb"); if(!f) return false;
  fwrite(data.data(),1,data.size(),f); fflush(f); fclose(f);
  if(fileExists(path)) CopyFileW(path.c_str(),(path+L".bak").c_str(),FALSE);
  DeleteFileW(path.c_str());
  return MoveFileW(tmp.c_str(),path.c_str())!=0;
}
static bool readFileStr(const ws& path,std::string& out){ FILE* f=_wfopen(path.c_str(),L"rb"); if(!f) return false; char buf[8192]; size_t n; out.clear(); while((n=fread(buf,1,sizeof buf,f))>0) out.append(buf,n); fclose(f); return true; }

// SHA-256 (public-domain style implementation) for PIN hashing
struct Sha256{ unsigned int h[8]; unsigned long long len; unsigned char buf[64]; int buflen;
  Sha256(){ reset(); } void reset(){ h[0]=0x6a09e667;h[1]=0xbb67ae85;h[2]=0x3c6ef372;h[3]=0xa54ff53a;h[4]=0x510e527f;h[5]=0x9b05688c;h[6]=0x1f83d9ab;h[7]=0x5be0cd19; len=0; buflen=0; }
  static unsigned int rr(unsigned int x,int n){ return (x>>n)|(x<<(32-n)); }
  void block(const unsigned char* p){ static const unsigned int K[64]={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
    unsigned int w[64]; for(int i=0;i<16;i++) w[i]=(p[i*4]<<24)|(p[i*4+1]<<16)|(p[i*4+2]<<8)|p[i*4+3];
    for(int i=16;i<64;i++){ unsigned int s0=rr(w[i-15],7)^rr(w[i-15],18)^(w[i-15]>>3); unsigned int s1=rr(w[i-2],17)^rr(w[i-2],19)^(w[i-2]>>10); w[i]=w[i-16]+s0+w[i-7]+s1; }
    unsigned int a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
    for(int i=0;i<64;i++){ unsigned int S1=rr(e,6)^rr(e,11)^rr(e,25); unsigned int ch=(e&f)^(~e&g); unsigned int t1=hh+S1+ch+K[i]+w[i]; unsigned int S0=rr(a,2)^rr(a,13)^rr(a,22); unsigned int mj=(a&b)^(a&c)^(b&c); unsigned int t2=S0+mj; hh=g;g=f;f=e;e=d+t1;d=c;c=b;b=a;a=t1+t2; }
    h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=hh; }
  void update(const unsigned char* p,size_t n){ len+=n; while(n){ int take=64-buflen; if(take>(int)n)take=n; memcpy(buf+buflen,p,take); buflen+=take; p+=take; n-=take; if(buflen==64){ block(buf); buflen=0; } } }
  std::string hex(){ unsigned long long bits=len*8; unsigned char pad=0x80; update(&pad,1); unsigned char z=0; while(buflen!=56) update(&z,1); unsigned char lb[8]; for(int i=0;i<8;i++) lb[i]=(bits>>(56-8*i))&255; // manual final block feed without len change
    for(int i=0;i<8;i++){ buf[buflen++]=lb[i]; if(buflen==64){ block(buf); buflen=0; } }
    char out[65]; for(int i=0;i<8;i++) sprintf(out+i*8,"%08x",h[i]); return out; } };
static std::string sha256hex(const std::string& s){ Sha256 h; h.update((const unsigned char*)s.data(),s.size()); return h.hex(); }

// ---------- data model ----------
static const wchar_t* CATEGORIES[5]={L"Sandwichs & Tacos",L"Poutines",L"Box & Plats",L"Suppléments & Boissons",L"Pack & Promotion"};
static const wchar_t* ACHAT_CATS[4]={L"Ingrédients",L"Boissons",L"Emballage",L"Autre"};
struct Produit{ int id=0,prix=0,categorie=0,ordre=0; ws nom,image,composition; bool actif=true; };
struct Ligne{ int produitId=0,prix=0,qte=0; ws nom,composition; };
struct Vente{ int id=0,total=0,recu=0,monnaie=0,remise=0,numero=0,table=0; bool annulee=false; ws dateHeure,vendeur,remiseDetail; std::vector<Ligne> lignes; };
struct Attente{ int id=0,total=0,remise=0,numero=0,table=0; ws dateHeure,remiseDetail; std::vector<Ligne> lignes; };
struct Utilisateur{ ws nom,role,sel,hash; };
struct Ingredient{ int id=0; ws nom,unite; double qte=0,seuil=0,coutMoyen=0; };
struct Achat{ int id=0,total=0,ingredientId=0; ws date,article,categorie,unite,fournisseur,note; double qte=0,prixUnitaire=0; };
struct Cloture{ ws date,dateHeure,utilisateur; int tickets=0,ca=0,annulations=0,remises=0,fond=0,especes=0,achats=0; };
struct Db{
  std::vector<Produit> produits; std::vector<Vente> ventes; std::vector<Attente> attentes;
  std::vector<Utilisateur> users; std::vector<Ingredient> stock; std::vector<Cloture> clotures;
  std::vector<Achat> achats; Attente tables[8]; bool tableOcc[8]={0}; int nextTicket=1;
  std::map<ws,ws> reglages; int nextProd=1,nextVente=1,nextAtt=1,nextIng=1,nextAchat=1;
  ws get(const ws& k,const ws& d=L"") const { auto it=reglages.find(k); return it==reglages.end()?d:it->second; }
  void set(const ws& k,const ws& v){ reglages[k]=v; }
  Produit* prodById(int id){ for(auto&p:produits) if(p.id==id) return &p; return NULL; }
  Ingredient* ingById(int id){ for(auto&g:stock) if(g.id==id) return &g; return NULL; }
  // V2.3.3: no day closing/locking anymore; legacy clotures rows are kept in the file but ignored.
};
static Db g_db;
static ws dataFile(){ return g_dataDir+L"\\caisse-win7.dat"; } // legacy export/migration only
static ws sqliteFile(){ return g_dataDir+L"\\caisse-win7.db"; }
static void seedDb(Db& db){
  struct M{ const wchar_t* n; int p,c; const wchar_t* img; };
  static const M menu[]={
    {L"Sandwich shawarma",350,0,L"01-sandwich-shawarma.jpg"},{L"Chicken Cheese",400,0,L"06-chees-crispy-normal.jpg"},
    {L"Sandwich shawarma double",450,0,L"02-sandwich-shawarma-double.jpg"},{L"Chicken Cheese Double",550,0,L"07-chees-double.jpg"},
    {L"Tacos shawarma",550,0,L"04-tacos-shawarma.jpg"},
    {L"Tacos crispy",550,0,L"23-tacos-crispy.jpg"},{L"Tacos mixte",700,0,L"24-tacos-mixte.jpg"},
    {L"Poutine crispy",450,1,L"21-poutine-crispy.jpg"},{L"Poutine shawarma",550,1,L"22-poutine-shawarma.jpg"},
    {L"Box Kentucky 4 pièces",500,2,L"08-box-kentucky-4-pieces.jpg"},{L"Plat shawarma Arabia",600,2,L"11-plat-shawarma-arabia.jpg"},
    {L"Plat mixte",700,2,L"13-plat-mixte.jpg"},{L"Box Kentucky 8 pièces",900,2,L"09-box-kentucky-8-pieces.jpg"},
    {L"Plat shawarma moyen (2 pers.)",1000,2,L"12-plat-shawarma-moyenne.jpg"},{L"Grand plat (4 pers.)",1800,2,L"15-plat-grand.jpg"},
    {L"Sauce toumia",50,3,L"18-supplement-sauce-toumia.jpg"},{L"Salade",100,3,L"16-supplement-salade.jpg"},
    {L"Frites",150,3,L"17-supplement-frites.jpg"},{L"Canettes",100,3,L"19-les-canettes.jpg"},
    {L"Boissons 1L",150,3,L"20-boissons-1l.jpg"}};
  for(int i=0;i<20;i++){ Produit p; p.id=db.nextProd++; p.nom=menu[i].n; p.prix=menu[i].p; p.categorie=menu[i].c; p.image=menu[i].img; p.ordre=i; db.produits.push_back(p); }
  const wchar_t* un[]={L"Admin",L"Vendeur 1",L"Vendeur 2",L"Vendeur 3",L"Vendeur 4"};
  for(int i=0;i<5;i++){ Utilisateur u; u.nom=un[i]; u.role=i==0?L"admin":L"vendeur"; db.users.push_back(u); }
  struct I{ const wchar_t* n; const wchar_t* u; double s; };
  static const I ing[]={{L"Pain tortilla",L"pièce",20},{L"Poulet shawarma",L"kg",5},{L"Frites",L"kg",5},{L"Fromage",L"kg",2},{L"Salade",L"kg",2},{L"Sauce toumia",L"L",2},{L"Canettes",L"pièce",24},{L"Boissons 1L",L"pièce",12}};
  for(auto&i:ing){ Ingredient g; g.id=db.nextIng++; g.nom=i.n; g.unite=i.u; g.seuil=i.s; db.stock.push_back(g); }
  db.set(L"pin_actif",L"0"); db.set(L"impression_active",L"1"); db.set(L"largeur_rouleau",L"58"); db.set(L"imprimante",L"237B"); db.set(L"theme",L"jour"); db.set(L"vendeur_nom",L"Azzedine"); db.set(L"alerte_table",L"0");
  db.set(L"tiroir_mode",L"off"); db.set(L"tiroir_com",L"COM1"); db.set(L"fond_caisse",L"0");
}
static std::string serializeDb(const Db& db){
  ws o=L"SHAWARMA213-CAISSE-WIN7-2\n";
  o+=fmt(L"META\t%d\t%d\t%d\t%d\t%d\t%d\n",db.nextProd,db.nextVente,db.nextAtt,db.nextIng,db.nextAchat,db.nextTicket);
  for(auto&kv:db.reglages) o+=L"REG\t"+esc(kv.first)+L"\t"+esc(kv.second)+L"\n";
  for(auto&p:db.produits) o+=fmt(L"PROD\t%d\t%d\t%d\t%d\t%d\t",p.id,p.prix,p.categorie,p.ordre,p.actif?1:0)+esc(p.nom)+L"\t"+esc(p.image)+L"\t"+esc(p.composition)+L"\n";
  for(auto&u:db.users) o+=L"USER\t"+esc(u.nom)+L"\t"+esc(u.role)+L"\t"+esc(u.sel)+L"\t"+esc(u.hash)+L"\n";
  for(auto&v:db.ventes){ o+=fmt(L"VENTE\t%d\t%d\t%d\t%d\t%d\t%d\t",v.id,v.total,v.recu,v.monnaie,v.remise,v.annulee?1:0)+esc(v.dateHeure)+L"\t"+esc(v.vendeur)+L"\t"+esc(v.remiseDetail)+fmt(L"\t%d\t%d\n",v.numero,v.table);
    for(auto&l:v.lignes) o+=fmt(L"VLIG\t%d\t%d\t%d\t%d\t",v.id,l.produitId,l.prix,l.qte)+esc(l.nom)+L"\t"+esc(l.composition)+L"\n"; }
  for(auto&a:db.attentes){ o+=fmt(L"ATT\t%d\t%d\t%d\t",a.id,a.total,a.remise)+esc(a.dateHeure)+L"\t"+esc(a.remiseDetail)+fmt(L"\t%d\t%d\n",a.numero,a.table);
    for(auto&l:a.lignes) o+=fmt(L"ALIG\t%d\t%d\t%d\t%d\t",a.id,l.produitId,l.prix,l.qte)+esc(l.nom)+L"\t"+esc(l.composition)+L"\n"; }
  for(int i=0;i<8;i++) if(db.tableOcc[i]){ const Attente&a=db.tables[i]; o+=fmt(L"TABLE\t%d\t%d\t%d\t",i+1,a.total,a.remise)+esc(a.dateHeure)+L"\t"+esc(a.remiseDetail)+fmt(L"\t%d\n",a.numero); for(auto&l:a.lignes) o+=fmt(L"TLIG\t%d\t%d\t%d\t%d\t",i+1,l.produitId,l.prix,l.qte)+esc(l.nom)+L"\t"+esc(l.composition)+L"\n"; }
  for(auto&g:db.stock) o+=fmt(L"ING\t%d\t%.3f\t%.3f\t",g.id,g.qte,g.seuil)+esc(g.nom)+L"\t"+esc(g.unite)+fmt(L"\t%.4f\n",g.coutMoyen);
  for(auto&a:db.achats) o+=fmt(L"ACHAT\t%d\t%.3f\t%.4f\t%d\t%d\t",a.id,a.qte,a.prixUnitaire,a.total,a.ingredientId)+esc(a.date)+L"\t"+esc(a.article)+L"\t"+esc(a.categorie)+L"\t"+esc(a.unite)+L"\t"+esc(a.fournisseur)+L"\t"+esc(a.note)+L"\n";
  for(auto&c:db.clotures) o+=fmt(L"CLOT\t%d\t%d\t%d\t%d\t%d\t%d\t",c.tickets,c.ca,c.annulations,c.remises,c.fond,c.especes)+esc(c.date)+L"\t"+esc(c.dateHeure)+L"\t"+esc(c.utilisateur)+fmt(L"\t%d\n",c.achats);
  return toU8(o);
}
static bool parseDb(const std::string& data,Db& db){
  ws all=toW(data); if(all.compare(0,22,L"SHAWARMA213-CAISSE-WIN7-")!=0) return false;
  db=Db(); size_t pos=0;
  std::map<int,size_t> venteIdx,attIdx;
  while(pos<all.size()){ size_t e=all.find(L'\n',pos); if(e==ws::npos)e=all.size(); ws line=all.substr(pos,e-pos); pos=e+1;
    if(line.empty()) continue; std::vector<ws> f=splitTab(line); if(f.empty()) continue;
    if(f[0]==L"META"&&f.size()>=5){ db.nextProd=toInt(f[1],1);db.nextVente=toInt(f[2],1);db.nextAtt=toInt(f[3],1);db.nextIng=toInt(f[4],1); if(f.size()>=6)db.nextAchat=toInt(f[5],1); if(f.size()>=7)db.nextTicket=toInt(f[6],1); }
    else if(f[0]==L"REG"&&f.size()>=3) db.reglages[f[1]]=f[2];
    else if(f[0]==L"PROD"&&f.size()>=8){ Produit p; p.id=toInt(f[1]);p.prix=toInt(f[2]);p.categorie=std::max(0,std::min(4,toInt(f[3])));p.ordre=toInt(f[4]);p.actif=f[5]==L"1";p.nom=f[6];p.image=f[7]; if(f.size()>=9)p.composition=f[8]; db.produits.push_back(p); }
    else if(f[0]==L"USER"&&f.size()>=5){ Utilisateur u; u.nom=f[1];u.role=f[2];u.sel=f[3];u.hash=f[4]; db.users.push_back(u); }
    else if(f[0]==L"VENTE"&&f.size()>=10){ Vente v; v.id=toInt(f[1]);v.total=toInt(f[2]);v.recu=toInt(f[3]);v.monnaie=toInt(f[4]);v.remise=toInt(f[5]);v.annulee=f[6]==L"1";v.dateHeure=f[7];v.vendeur=f[8];v.remiseDetail=f[9]; if(f.size()>=12){v.numero=toInt(f[10]);v.table=toInt(f[11]);} venteIdx[v.id]=db.ventes.size(); db.ventes.push_back(v); }
    else if(f[0]==L"VLIG"&&f.size()>=6){ auto it=venteIdx.find(toInt(f[1])); if(it!=venteIdx.end()){ Ligne l; l.produitId=toInt(f[2]);l.prix=toInt(f[3]);l.qte=toInt(f[4]);l.nom=f[5]; if(f.size()>=7)l.composition=f[6]; db.ventes[it->second].lignes.push_back(l); } }
    else if(f[0]==L"ATT"&&f.size()>=6){ Attente a; a.id=toInt(f[1]);a.total=toInt(f[2]);a.remise=toInt(f[3]);a.dateHeure=f[4];a.remiseDetail=f[5]; if(f.size()>=8){a.numero=toInt(f[6]);a.table=toInt(f[7]);} attIdx[a.id]=db.attentes.size(); db.attentes.push_back(a); }
    else if(f[0]==L"ALIG"&&f.size()>=6){ auto it=attIdx.find(toInt(f[1])); if(it!=attIdx.end()){ Ligne l; l.produitId=toInt(f[2]);l.prix=toInt(f[3]);l.qte=toInt(f[4]);l.nom=f[5]; if(f.size()>=7)l.composition=f[6]; db.attentes[it->second].lignes.push_back(l); } }
    else if(f[0]==L"TABLE"&&f.size()>=6){ int i=toInt(f[1])-1; if(i>=0&&i<8){ Attente a; a.table=i+1;a.total=toInt(f[2]);a.remise=toInt(f[3]);a.dateHeure=f[4];a.remiseDetail=f[5]; if(f.size()>=7)a.numero=toInt(f[6]); db.tables[i]=a; db.tableOcc[i]=true; } }
    else if(f[0]==L"TLIG"&&f.size()>=6){ int i=toInt(f[1])-1; if(i>=0&&i<8){ Ligne l; l.produitId=toInt(f[2]);l.prix=toInt(f[3]);l.qte=toInt(f[4]);l.nom=f[5]; if(f.size()>=7)l.composition=f[6]; db.tables[i].lignes.push_back(l); db.tableOcc[i]=true; } }
    else if(f[0]==L"ING"&&f.size()>=6){ Ingredient g; g.id=toInt(f[1]);g.qte=toDbl(f[2]);g.seuil=toDbl(f[3]);g.nom=f[4];g.unite=f[5]; if(f.size()>=7)g.coutMoyen=toDbl(f[6]); db.stock.push_back(g); }
    else if(f[0]==L"ACHAT"&&f.size()>=12){ Achat a; a.id=toInt(f[1]);a.qte=toDbl(f[2]);a.prixUnitaire=toDbl(f[3]);a.total=toInt(f[4]);a.ingredientId=toInt(f[5]);a.date=f[6];a.article=f[7];a.categorie=f[8];a.unite=f[9];a.fournisseur=f[10];a.note=f[11]; db.achats.push_back(a); }
    else if(f[0]==L"CLOT"&&f.size()>=10){ Cloture c; c.tickets=toInt(f[1]);c.ca=toInt(f[2]);c.annulations=toInt(f[3]);c.remises=toInt(f[4]);c.fond=toInt(f[5]);c.especes=toInt(f[6]);c.date=f[7];c.dateHeure=f[8];c.utilisateur=f[9]; if(f.size()>=11)c.achats=toInt(f[10]); db.clotures.push_back(c); }
  }
  for(auto&a:db.achats) db.nextAchat=std::max(db.nextAchat,a.id+1);
  // migration Win7: no Tacos M, crispy M=550, paper 58mm, printer 237B
  db.produits.erase(std::remove_if(db.produits.begin(),db.produits.end(),[](const Produit&p){return p.nom==L"Tacos M";}),db.produits.end());
  for(auto&p:db.produits) if(p.nom==L"Tacos crispy"&&p.prix==600) p.prix=550;
  if(db.get(L"largeur_rouleau").empty()||db.get(L"largeur_rouleau")==L"80") db.set(L"largeur_rouleau",L"58");
  if(db.get(L"imprimante").empty()) db.set(L"imprimante",L"237B");
  for(auto&v:db.ventes){ if(!v.numero) v.numero=db.nextTicket++; db.nextTicket=std::max(db.nextTicket,v.numero+1); }
  return true;
}

// ---------- SQLite embedded (amalgamation, static, no DLL to install) ----------
// Primary store: caisse-win7.db (relational tables, one transaction per save,
// synchronous=FULL). caisse-win7.dat stays as legacy export + migration source.
static bool sqlExec(sqlite3* db,const char* sql){ char* e=NULL; int rc=sqlite3_exec(db,sql,NULL,NULL,&e); if(e)sqlite3_free(e); return rc==SQLITE_OK; }
static sqlite3* sqlOpen(const ws& path,bool readonly=false){
  sqlite3* db=NULL;
  int rc=sqlite3_open16(path.c_str(),&db);
  if(rc!=SQLITE_OK){ if(db)sqlite3_close(db); return NULL; }
  sqlite3_busy_timeout(db,5000);
  sqlExec(db,"PRAGMA foreign_keys=ON; PRAGMA synchronous=FULL; PRAGMA temp_store=MEMORY;");
  if(!readonly) sqlExec(db,"PRAGMA journal_mode=WAL;");
  return db;
}
static bool sqlIntegrity(sqlite3* db){
  sqlite3_stmt* st=NULL; bool ok=false;
  if(sqlite3_prepare_v2(db,"PRAGMA integrity_check;",-1,&st,NULL)==SQLITE_OK&&sqlite3_step(st)==SQLITE_ROW){
    const unsigned char* t=sqlite3_column_text(st,0); ok=t&&strcmp((const char*)t,"ok")==0;
  }
  if(st)sqlite3_finalize(st);
  return ok;
}
struct SqlStmt{ sqlite3_stmt* st; bool ok;
  SqlStmt(sqlite3* db,const char* sql):st(NULL),ok(sqlite3_prepare_v2(db,sql,-1,&st,NULL)==SQLITE_OK){}
  ~SqlStmt(){ if(st)sqlite3_finalize(st); }
  void i(int n,int v){ sqlite3_bind_int(st,n,v); }
  void d(int n,double v){ sqlite3_bind_double(st,n,v); }
  void t(int n,const ws& v){ std::string u=toU8(v); sqlite3_bind_text(st,n,u.c_str(),(int)u.size(),SQLITE_TRANSIENT); }
  bool run(){ return ok&&sqlite3_step(st)==SQLITE_DONE; }
  bool row(){ return ok&&sqlite3_step(st)==SQLITE_ROW; }
  int ci(int n){ return sqlite3_column_int(st,n); }
  double cd(int n){ return sqlite3_column_double(st,n); }
  ws ct(int n){ const unsigned char* x=sqlite3_column_text(st,n); return x?toW((const char*)x):ws(); }
};
static const char* SQL_SCHEMA=
 "CREATE TABLE IF NOT EXISTS meta(k TEXT PRIMARY KEY,v INTEGER NOT NULL);"
 "CREATE TABLE IF NOT EXISTS reglages(k TEXT PRIMARY KEY,v TEXT NOT NULL);"
 "CREATE TABLE IF NOT EXISTS produits(id INTEGER PRIMARY KEY,prix INTEGER,categorie INTEGER,ordre INTEGER,actif INTEGER,nom TEXT,image TEXT,composition TEXT);"
 "CREATE TABLE IF NOT EXISTS users(nom TEXT,role TEXT,sel TEXT,hash TEXT);"
 "CREATE TABLE IF NOT EXISTS ventes(id INTEGER PRIMARY KEY,total INTEGER,recu INTEGER,monnaie INTEGER,remise INTEGER,annulee INTEGER,date_heure TEXT,vendeur TEXT,remise_detail TEXT,numero INTEGER,table_no INTEGER);"
 "CREATE TABLE IF NOT EXISTS vente_lignes(vente_id INTEGER REFERENCES ventes(id) ON DELETE CASCADE,produit_id INTEGER,prix INTEGER,qte INTEGER,nom TEXT,composition TEXT);"
 "CREATE TABLE IF NOT EXISTS attentes(id INTEGER PRIMARY KEY,total INTEGER,remise INTEGER,date_heure TEXT,remise_detail TEXT,numero INTEGER,table_no INTEGER);"
 "CREATE TABLE IF NOT EXISTS attente_lignes(attente_id INTEGER REFERENCES attentes(id) ON DELETE CASCADE,produit_id INTEGER,prix INTEGER,qte INTEGER,nom TEXT,composition TEXT);"
 "CREATE TABLE IF NOT EXISTS tables_occ(table_no INTEGER PRIMARY KEY,total INTEGER,remise INTEGER,date_heure TEXT,remise_detail TEXT,numero INTEGER);"
 "CREATE TABLE IF NOT EXISTS table_lignes(table_no INTEGER REFERENCES tables_occ(table_no) ON DELETE CASCADE,produit_id INTEGER,prix INTEGER,qte INTEGER,nom TEXT,composition TEXT);"
 "CREATE TABLE IF NOT EXISTS stock(id INTEGER PRIMARY KEY,qte REAL,seuil REAL,nom TEXT,unite TEXT,cout_moyen REAL);"
 "CREATE TABLE IF NOT EXISTS achats(id INTEGER PRIMARY KEY,qte REAL,prix_unitaire REAL,total INTEGER,ingredient_id INTEGER,date TEXT,article TEXT,categorie TEXT,unite TEXT,fournisseur TEXT,note TEXT);"
 "CREATE TABLE IF NOT EXISTS clotures(tickets INTEGER,ca INTEGER,annulations INTEGER,remises INTEGER,fond INTEGER,especes INTEGER,date TEXT,date_heure TEXT,utilisateur TEXT,achats INTEGER);"
 "CREATE INDEX IF NOT EXISTS idx_ventes_date ON ventes(date_heure);"
 "CREATE INDEX IF NOT EXISTS idx_ventes_numero ON ventes(numero);"
 "CREATE INDEX IF NOT EXISTS idx_achats_date ON achats(date);"
 "PRAGMA user_version=1; PRAGMA application_id=213213;";
static bool saveDbTo(const ws& path,const Db& db){
  sqlite3* h=sqlOpen(path); if(!h) return false;
  bool ok=sqlExec(h,SQL_SCHEMA)&&sqlExec(h,"BEGIN IMMEDIATE;");
  if(ok) ok=sqlExec(h,"DELETE FROM vente_lignes;DELETE FROM attente_lignes;DELETE FROM table_lignes;"
    "DELETE FROM ventes;DELETE FROM attentes;DELETE FROM tables_occ;DELETE FROM produits;DELETE FROM users;"
    "DELETE FROM stock;DELETE FROM achats;DELETE FROM clotures;DELETE FROM reglages;DELETE FROM meta;");
  if(ok){ SqlStmt q(h,"INSERT INTO meta(k,v) VALUES(?,?)");
    const char* ks[6]={"nextProd","nextVente","nextAtt","nextIng","nextAchat","nextTicket"};
    int vs[6]={db.nextProd,db.nextVente,db.nextAtt,db.nextIng,db.nextAchat,db.nextTicket};
    for(int i=0;i<6&&ok;i++){ sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);q.t(1,toW(ks[i]));q.i(2,vs[i]);ok=q.run(); } }
  if(ok){ SqlStmt q(h,"INSERT INTO reglages(k,v) VALUES(?,?)");
    for(auto&kv:db.reglages){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);q.t(1,kv.first);q.t(2,kv.second);ok=q.run(); } }
  if(ok){ SqlStmt q(h,"INSERT INTO produits VALUES(?,?,?,?,?,?,?,?)");
    for(auto&p:db.produits){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,p.id);q.i(2,p.prix);q.i(3,p.categorie);q.i(4,p.ordre);q.i(5,p.actif?1:0);q.t(6,p.nom);q.t(7,p.image);q.t(8,p.composition);ok=q.run(); } }
  if(ok){ SqlStmt q(h,"INSERT INTO users VALUES(?,?,?,?)");
    for(auto&u:db.users){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);q.t(1,u.nom);q.t(2,u.role);q.t(3,u.sel);q.t(4,u.hash);ok=q.run(); } }
  if(ok){ SqlStmt q(h,"INSERT INTO ventes VALUES(?,?,?,?,?,?,?,?,?,?,?)");
    SqlStmt l(h,"INSERT INTO vente_lignes VALUES(?,?,?,?,?,?)");
    for(auto&v:db.ventes){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,v.id);q.i(2,v.total);q.i(3,v.recu);q.i(4,v.monnaie);q.i(5,v.remise);q.i(6,v.annulee?1:0);
      q.t(7,v.dateHeure);q.t(8,v.vendeur);q.t(9,v.remiseDetail);q.i(10,v.numero);q.i(11,v.table);ok=q.run();
      for(auto&x:v.lignes){ if(!ok)break; sqlite3_reset(l.st);sqlite3_clear_bindings(l.st);
        l.i(1,v.id);l.i(2,x.produitId);l.i(3,x.prix);l.i(4,x.qte);l.t(5,x.nom);l.t(6,x.composition);ok=l.run(); } } }
  if(ok){ SqlStmt q(h,"INSERT INTO attentes VALUES(?,?,?,?,?,?,?)");
    SqlStmt l(h,"INSERT INTO attente_lignes VALUES(?,?,?,?,?,?)");
    for(auto&a:db.attentes){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,a.id);q.i(2,a.total);q.i(3,a.remise);q.t(4,a.dateHeure);q.t(5,a.remiseDetail);q.i(6,a.numero);q.i(7,a.table);ok=q.run();
      for(auto&x:a.lignes){ if(!ok)break; sqlite3_reset(l.st);sqlite3_clear_bindings(l.st);
        l.i(1,a.id);l.i(2,x.produitId);l.i(3,x.prix);l.i(4,x.qte);l.t(5,x.nom);l.t(6,x.composition);ok=l.run(); } } }
  if(ok){ SqlStmt q(h,"INSERT INTO tables_occ VALUES(?,?,?,?,?,?)");
    SqlStmt l(h,"INSERT INTO table_lignes VALUES(?,?,?,?,?,?)");
    for(int i=0;i<8;i++){ if(!ok||!db.tableOcc[i])continue; const Attente&a=db.tables[i];
      sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,i+1);q.i(2,a.total);q.i(3,a.remise);q.t(4,a.dateHeure);q.t(5,a.remiseDetail);q.i(6,a.numero);ok=q.run();
      for(auto&x:a.lignes){ if(!ok)break; sqlite3_reset(l.st);sqlite3_clear_bindings(l.st);
        l.i(1,i+1);l.i(2,x.produitId);l.i(3,x.prix);l.i(4,x.qte);l.t(5,x.nom);l.t(6,x.composition);ok=l.run(); } } }
  if(ok){ SqlStmt q(h,"INSERT INTO stock VALUES(?,?,?,?,?,?)");
    for(auto&g:db.stock){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,g.id);q.d(2,g.qte);q.d(3,g.seuil);q.t(4,g.nom);q.t(5,g.unite);q.d(6,g.coutMoyen);ok=q.run(); } }
  if(ok){ SqlStmt q(h,"INSERT INTO achats VALUES(?,?,?,?,?,?,?,?,?,?,?)");
    for(auto&a:db.achats){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,a.id);q.d(2,a.qte);q.d(3,a.prixUnitaire);q.i(4,a.total);q.i(5,a.ingredientId);
      q.t(6,a.date);q.t(7,a.article);q.t(8,a.categorie);q.t(9,a.unite);q.t(10,a.fournisseur);q.t(11,a.note);ok=q.run(); } }
  if(ok){ SqlStmt q(h,"INSERT INTO clotures VALUES(?,?,?,?,?,?,?,?,?,?)");
    for(auto&c:db.clotures){ if(!ok)break; sqlite3_reset(q.st);sqlite3_clear_bindings(q.st);
      q.i(1,c.tickets);q.i(2,c.ca);q.i(3,c.annulations);q.i(4,c.remises);q.i(5,c.fond);q.i(6,c.especes);
      q.t(7,c.date);q.t(8,c.dateHeure);q.t(9,c.utilisateur);q.i(10,c.achats);ok=q.run(); } }
  if(ok) ok=sqlExec(h,"COMMIT;"); else sqlExec(h,"ROLLBACK;");
  if(ok) ok=sqlIntegrity(h);
  sqlite3_close(h);
  return ok;
}
static bool loadDbFrom(const ws& path,Db& db){
  if(!fileExists(path)) return false;
  sqlite3* h=sqlOpen(path,true); if(!h) return false;
  bool ok=sqlIntegrity(h);
  Db nd;
  if(ok){ SqlStmt q(h,"SELECT k,v FROM meta"); ok=q.ok;
    while(ok&&q.row()){ ws k=q.ct(0); int v=q.ci(1);
      if(k==L"nextProd")nd.nextProd=v; else if(k==L"nextVente")nd.nextVente=v;
      else if(k==L"nextAtt")nd.nextAtt=v; else if(k==L"nextIng")nd.nextIng=v;
      else if(k==L"nextAchat")nd.nextAchat=v; else if(k==L"nextTicket")nd.nextTicket=v; } }
  if(ok){ SqlStmt q(h,"SELECT k,v FROM reglages"); ok=q.ok; while(ok&&q.row()) nd.reglages[q.ct(0)]=q.ct(1); }
  if(ok){ SqlStmt q(h,"SELECT * FROM produits ORDER BY ordre,id"); ok=q.ok;
    while(ok&&q.row()){ Produit p; p.id=q.ci(0);p.prix=q.ci(1);p.categorie=q.ci(2);p.ordre=q.ci(3);p.actif=q.ci(4)!=0;p.nom=q.ct(5);p.image=q.ct(6);p.composition=q.ct(7); nd.produits.push_back(p); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM users"); ok=q.ok;
    while(ok&&q.row()){ Utilisateur u; u.nom=q.ct(0);u.role=q.ct(1);u.sel=q.ct(2);u.hash=q.ct(3); nd.users.push_back(u); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM ventes ORDER BY id"); ok=q.ok;
    while(ok&&q.row()){ Vente v; v.id=q.ci(0);v.total=q.ci(1);v.recu=q.ci(2);v.monnaie=q.ci(3);v.remise=q.ci(4);v.annulee=q.ci(5)!=0;v.dateHeure=q.ct(6);v.vendeur=q.ct(7);v.remiseDetail=q.ct(8);v.numero=q.ci(9);v.table=q.ci(10); nd.ventes.push_back(v); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM vente_lignes ORDER BY rowid"); ok=q.ok;
    std::map<int,size_t> idx; for(size_t i=0;i<nd.ventes.size();i++)idx[nd.ventes[i].id]=i;
    while(ok&&q.row()){ auto it=idx.find(q.ci(0)); if(it==idx.end())continue; Ligne l; l.produitId=q.ci(1);l.prix=q.ci(2);l.qte=q.ci(3);l.nom=q.ct(4);l.composition=q.ct(5); nd.ventes[it->second].lignes.push_back(l); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM attentes ORDER BY id"); ok=q.ok;
    while(ok&&q.row()){ Attente a; a.id=q.ci(0);a.total=q.ci(1);a.remise=q.ci(2);a.dateHeure=q.ct(3);a.remiseDetail=q.ct(4);a.numero=q.ci(5);a.table=q.ci(6); nd.attentes.push_back(a); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM attente_lignes ORDER BY rowid"); ok=q.ok;
    std::map<int,size_t> idx; for(size_t i=0;i<nd.attentes.size();i++)idx[nd.attentes[i].id]=i;
    while(ok&&q.row()){ auto it=idx.find(q.ci(0)); if(it==idx.end())continue; Ligne l; l.produitId=q.ci(1);l.prix=q.ci(2);l.qte=q.ci(3);l.nom=q.ct(4);l.composition=q.ct(5); nd.attentes[it->second].lignes.push_back(l); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM tables_occ ORDER BY table_no"); ok=q.ok;
    while(ok&&q.row()){ int i=q.ci(0)-1; if(i<0||i>7)continue; Attente a; a.table=i+1;a.total=q.ci(1);a.remise=q.ci(2);a.dateHeure=q.ct(3);a.remiseDetail=q.ct(4);a.numero=q.ci(5); nd.tables[i]=a; nd.tableOcc[i]=true; } }
  if(ok){ SqlStmt q(h,"SELECT * FROM table_lignes ORDER BY rowid"); ok=q.ok;
    while(ok&&q.row()){ int i=q.ci(0)-1; if(i<0||i>7)continue; Ligne l; l.produitId=q.ci(1);l.prix=q.ci(2);l.qte=q.ci(3);l.nom=q.ct(4);l.composition=q.ct(5); nd.tables[i].lignes.push_back(l); nd.tableOcc[i]=true; } }
  if(ok){ SqlStmt q(h,"SELECT * FROM stock ORDER BY id"); ok=q.ok;
    while(ok&&q.row()){ Ingredient g; g.id=q.ci(0);g.qte=q.cd(1);g.seuil=q.cd(2);g.nom=q.ct(3);g.unite=q.ct(4);g.coutMoyen=q.cd(5); nd.stock.push_back(g); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM achats ORDER BY id"); ok=q.ok;
    while(ok&&q.row()){ Achat a; a.id=q.ci(0);a.qte=q.cd(1);a.prixUnitaire=q.cd(2);a.total=q.ci(3);a.ingredientId=q.ci(4);a.date=q.ct(5);a.article=q.ct(6);a.categorie=q.ct(7);a.unite=q.ct(8);a.fournisseur=q.ct(9);a.note=q.ct(10); nd.achats.push_back(a); } }
  if(ok){ SqlStmt q(h,"SELECT * FROM clotures ORDER BY rowid"); ok=q.ok;
    while(ok&&q.row()){ Cloture c; c.tickets=q.ci(0);c.ca=q.ci(1);c.annulations=q.ci(2);c.remises=q.ci(3);c.fond=q.ci(4);c.especes=q.ci(5);c.date=q.ct(6);c.dateHeure=q.ct(7);c.utilisateur=q.ct(8);c.achats=q.ci(9); nd.clotures.push_back(c); } }
  sqlite3_close(h);
  if(!ok||nd.produits.empty()) return false;
  // same migrations as legacy parse
  nd.produits.erase(std::remove_if(nd.produits.begin(),nd.produits.end(),[](const Produit&p){return p.nom==L"Tacos M";}),nd.produits.end());
  for(auto&p:nd.produits) if(p.nom==L"Tacos crispy"&&p.prix==600) p.prix=550;
  if(nd.get(L"largeur_rouleau").empty()||nd.get(L"largeur_rouleau")==L"80") nd.set(L"largeur_rouleau",L"58");
  if(nd.get(L"imprimante").empty()) nd.set(L"imprimante",L"237B");
  db=nd; return true;
}
static bool sqliteBackupFile(const ws& src,const ws& dst){
  sqlite3* in=sqlOpen(src,true); if(!in) return false;
  DeleteFileW(dst.c_str());
  sqlite3* out=NULL;
  if(sqlite3_open16(dst.c_str(),&out)!=SQLITE_OK){ if(out)sqlite3_close(out); sqlite3_close(in); return false; }
  sqlite3_backup* b=sqlite3_backup_init(out,"main",in,"main");
  bool ok=b&&sqlite3_backup_step(b,-1)==SQLITE_DONE;
  if(b) ok=(sqlite3_backup_finish(b)==SQLITE_OK)&&ok;
  ok=ok&&sqlIntegrity(out);
  sqlite3_close(out); sqlite3_close(in);
  if(!ok) DeleteFileW(dst.c_str());
  return ok;
}
static bool saveDb(){
  ensureDir(g_dataDir);
  bool ok=saveDbTo(sqliteFile(),g_db);
  bool legacy=writeFileAtomic(dataFile(),serializeDb(g_db)); // export/fallback, never masks SQLite failure
  return ok&&legacy;
}
static bool loadDb(){
  ensureDir(g_dataDir);
  if(loadDbFrom(sqliteFile(),g_db)) return true;
  std::string data; // migrate legacy .dat (or its .bak) into SQLite, keep the file
  if((readFileStr(dataFile(),data)&&parseDb(data,g_db))||
     (readFileStr(dataFile()+L".bak",data)&&parseDb(data,g_db)))
    return saveDb();
  g_db=Db(); seedDb(g_db); return saveDb();
}

// sale math
static int lignesTotal(const std::vector<Ligne>& ls){ int t=0; for(auto&l:ls)t+=l.prix*l.qte; return t; }
static int remiseCalc(int brut,const ws& detail){ // detail "10%" or "100DA"
  if(detail.empty()||brut<=0) return 0; int r=0;
  if(detail[detail.size()-1]==L'%') r=(int)floor(brut*toDbl(detail)/100.0+0.5);
  else r=toInt(detail);
  if(r<0)r=0; if(r>brut)r=brut; return r;
}

// ---------- achats / bilan ----------
static int achatTotalCalc(double qte,double prixUnit){ return (int)floor(qte*prixUnit+0.5); }
static long achatsTotalPeriode(const Db& db,const ws& from,const ws& to){
  long t=0; for(auto&a:db.achats) if(a.date>=from&&a.date<=to) t+=a.total; return t; }
static long ventesCaPeriode(const Db& db,const ws& from,const ws& to){
  long t=0; for(auto&v:db.ventes){ ws d=v.dateHeure.substr(0,10); if(!v.annulee&&d>=from&&d<=to) t+=v.total; } return t; }
static bool achatApplyStock(Db& db,const Achat& a,ws& err){
  if(!a.ingredientId) return true;
  Ingredient* g=db.ingById(a.ingredientId);
  if(!g){ err=L"Ingrédient de stock introuvable."; return false; }
  double nq=g->qte+a.qte;
  g->coutMoyen=nq>0?(g->qte*g->coutMoyen+a.total)/nq:0;
  g->qte=nq; return true;
}
static bool achatReverseStock(Db& db,const Achat& a,ws& err){
  if(!a.ingredientId) return true;
  Ingredient* g=db.ingById(a.ingredientId);
  if(!g) return true; // ingredient deleted meanwhile: expense record only
  if(g->qte+1e-9<a.qte){ err=L"Stock déjà consommé : impossible de retirer cet achat du stock (quantité restante insuffisante)."; return false; }
  double nq=g->qte-a.qte;
  double val=g->qte*g->coutMoyen-a.total; if(val<0)val=0;
  g->coutMoyen=nq>1e-9?val/nq:0; g->qte=nq; return true;
}
static bool chargeInterdite(const ws& s){ ws t=s; for(auto&c:t)c=towlower(c); return t.find(L"électric")!=ws::npos||t.find(L"electric")!=ws::npos||t.find(L"تريس")!=ws::npos||t==L"eau"||t.find(L"loyer")!=ws::npos||t.find(L"كراء")!=ws::npos; }
static bool achatAdd(Db& db,Achat a,ws& err){
  if(chargeInterdite(a.article)||chargeInterdite(a.categorie)){ err=L"Électricité, eau et loyer sont supprimés des Achats et du Bilan."; return false; }
  if(a.article.empty()){ err=L"Entrez l'article acheté."; return false; }
  if(a.qte<=0||a.prixUnitaire<=0){ err=L"Quantité et prix unitaire doivent être supérieurs à 0."; return false; }
  a.total=achatTotalCalc(a.qte,a.prixUnitaire);
  if(!achatApplyStock(db,a,err)) return false;
  a.id=db.nextAchat++; db.achats.push_back(a); return true;
}
static bool achatDelete(Db& db,int id,ws& err){
  for(size_t i=0;i<db.achats.size();i++) if(db.achats[i].id==id){
    if(!achatReverseStock(db,db.achats[i],err)) return false;
    db.achats.erase(db.achats.begin()+i); return true; }
  err=L"Achat introuvable."; return false;
}
static bool achatEdit(Db& db,int id,Achat na,ws& err){
  for(size_t i=0;i<db.achats.size();i++) if(db.achats[i].id==id){
    Achat old=db.achats[i];
    if(chargeInterdite(na.article)||chargeInterdite(na.categorie)){ err=L"Électricité, eau et loyer sont supprimés."; return false; }
    if(na.article.empty()||na.qte<=0||na.prixUnitaire<=0){ err=L"Article, quantité et prix unitaire invalides."; return false; }
    // simulate on a copy so a refusal changes nothing
    Db copy=db; ws e2;
    if(!achatReverseStock(copy,old,e2)){ err=e2; return false; }
    na.id=id; na.total=achatTotalCalc(na.qte,na.prixUnitaire);
    if(!achatApplyStock(copy,na,e2)){ err=e2; return false; }
    copy.achats[i]=na; db=copy; return true; }
  err=L"Achat introuvable."; return false;
}
// Delete a sale permanently (error/glitch correction). Admin only.
// XP edition has no recipe stock deduction on sales, so nothing to restore;
// held tickets (attentes) are untouched. Reports/bilan recompute from ventes.
static bool venteDelete(Db& db,int id,bool isAdmin,ws& err){
  if(!isAdmin){ err=L"Suppression réservée à l'administrateur."; return false; }
  for(size_t i=0;i<db.ventes.size();i++) if(db.ventes[i].id==id){
    db.ventes.erase(db.ventes.begin()+i); return true; }
  err=L"Vente introuvable."; return false;
}
static int quickCashAdd(int current,int amount){ return current+amount; }
// Monnaie a rendre : jamais negative, et 0 tant que le ticket est vide (total 0).
static int monnaieCalc(int total,int recu){ return total>0&&recu>total?recu-total:0; }
// Reçu vide = client a payé le montant exact : VALIDER passe, reçu = total,
// monnaie 0. Un montant tapé inférieur au total reste insuffisant.
static bool recuResolve(int total,const ws& text,int& recu){
  ws t=trim(text);
  if(t.empty()){ recu=total; return true; }
  recu=toInt(t,0);
  return recu>=total;
}

// ---------- fermeture / fenetre (V2.3.5) ----------
// Echap garde ses roles existants d'abord (clavier, recherche, annulation
// ticket) ; sinon il bascule plein ecran <-> fenetre reduite.
enum EscAct{ ESC_CLOSE_KB,ESC_CLEAR_SEARCH,ESC_CANCEL_TICKET,ESC_TOGGLE_WINDOW };
static EscAct escAction(bool kbOpen,bool vente,bool searchNonEmpty,bool ticketNonEmpty){
  if(kbOpen) return ESC_CLOSE_KB;
  if(vente&&searchNonEmpty) return ESC_CLEAR_SEARCH;
  if(vente&&ticketNonEmpty) return ESC_CANCEL_TICKET;
  return ESC_CANCEL_TICKET; // Échap never exits/toggles mid-sale; empty ticket = nothing
}
static ws closeDialogText(int ticketItems,int ticketTotalDA){
  ws s=L"Fermer la caisse ?\n\n";
  if(ticketItems>0)
    s+=fmt(L"Attention : ticket en cours (%d article(s), %s).\nIl sera perdu si vous fermez sans le mettre en attente.\n\n",
      ticketItems,money(ticketTotalDA).c_str());
  s+=L"Une sauvegarde complète (données + photos) sera faite avant la fermeture.";
  return s;
}
static bool g_fullscreen=true;
static bool g_closing=false;          // dialogue de fermeture deja ouvert
static bool g_closeBackupTried=false; // sauvegarde deja tentee dans le flux de fermeture

// ---------- printing (80mm ESC/POS receipt printer, e.g. XP-Q200) + drawer ----------
static std::vector<ws> enumPrinters(){
  std::vector<ws> out; DWORD need=0,count=0;
  EnumPrintersW(PRINTER_ENUM_LOCAL|PRINTER_ENUM_CONNECTIONS,NULL,4,NULL,0,&need,&count);
  if(!need) return out; std::vector<BYTE> buf(need);
  if(EnumPrintersW(PRINTER_ENUM_LOCAL|PRINTER_ENUM_CONNECTIONS,NULL,4,&buf[0],need,&need,&count)){
    PRINTER_INFO_4W* pi=(PRINTER_INFO_4W*)&buf[0];
    for(DWORD i=0;i<count;i++) if(pi[i].pPrinterName) out.push_back(pi[i].pPrinterName);
  } return out;
}
static bool rawToPrinter(const ws& printer,const std::string& data,ws& err){
  if(printer.empty()){ err=L"Aucune imprimante sélectionnée."; return false; }
  HANDLE h=NULL; if(!OpenPrinterW((LPWSTR)printer.c_str(),&h,NULL)){ err=L"Imprimante introuvable : "+printer; return false; }
  DOC_INFO_1W di; di.pDocName=(LPWSTR)L"Caisse Shawarma +213"; di.pOutputFile=NULL; di.pDatatype=(LPWSTR)L"RAW";
  bool ok=false;
  if(StartDocPrinterW(h,1,(LPBYTE)&di)){ if(StartPagePrinter(h)){ DWORD written=0; ok=WritePrinter(h,(LPVOID)data.data(),(DWORD)data.size(),&written)!=0&&written==data.size(); EndPagePrinter(h);} EndDocPrinter(h); }
  ClosePrinter(h);
  if(!ok) err=L"Échec d'envoi à l'imprimante (vérifiez câble USB, papier, alimentation).";
  return ok;
}
static std::string escposText(const ws& s){ // latin-1-ish: strip accents for thermal printer codepage safety
  ws t; for(size_t i=0;i<s.size();i++){ wchar_t c=s[i];
    switch(c){ case L'é':case L'è':case L'ê':case L'ë':c=L'e';break; case L'à':case L'â':c=L'a';break;
      case L'î':case L'ï':c=L'i';break; case L'ô':c=L'o';break; case L'û':case L'ù':c=L'u';break;
      case L'ç':c=L'c';break; case L'É':c=L'E';break; case L'À':c=L'A';break; case 0x2019:c=L'\'';break; }
    t+=c; }
  int n=WideCharToMultiByte(1252,0,t.c_str(),-1,NULL,0,NULL,NULL); std::string o(n-1,0);
  WideCharToMultiByte(1252,0,t.c_str(),-1,&o[0],n,NULL,NULL); return o;
}
static std::string ticketEscPos(const Vente& v,int widthMm,bool kick){
  int cols=widthMm<=58?32:48; std::string o="\x1b\x40"; // init
  o+="\x1b\x61\x01\x1b\x45\x01\x1d\x21\x11"; o+=escposText(L"SHAWARMA +213"); o+="\n";
  o+="\x1d\x21\x00\x1b\x45\x00"; o+=escposText(L"OUED RHIOU"); o+="\n";
  o+=escposText(L"Tel : 0552568615"); o+="\n";
  o+=escposText(dateFr(v.dateHeure.substr(0,10))+L" "+v.dateHeure.substr(11,5)+L"  "+v.vendeur); o+="\n"; o+=escposText((v.table?fmt(L"TABLE %d",v.table):ws(L"A EMPORTER"))+fmt(L" - Ticket N\u00b0 %d",v.numero?v.numero:v.id)); o+="\n";
  o+=std::string(cols,'-')+"\n"; o+="\x1b\x61\x00";
  for(auto&l:v.lignes){ ws left=fmt(L"%d x %s",l.qte,l.nom.c_str()); ws right=money(l.prix*l.qte);
    std::string ls=escposText(left),rs=escposText(right);
    if((int)(ls.size()+rs.size())>cols) ls=ls.substr(0,cols-rs.size()-1);
    o+=ls+std::string(cols-ls.size()-rs.size(),' ')+rs+"\n";
    if(!l.composition.empty()){ std::string cs=escposText(l.composition);
      while(!cs.empty()){ std::string part=cs.substr(0,cols-3); o+="   "+part+"\n"; cs=cs.size()>(size_t)(cols-3)?cs.substr(cols-3):""; } } }
  o+=std::string(cols,'-')+"\n";
  if(v.remise>0){ std::string ls=escposText(L"Remise "+v.remiseDetail),rs=escposText(L"-"+money(v.remise));
    o+=ls+std::string(cols-ls.size()-rs.size(),' ')+rs+"\n"; }
  o+="\x1b\x45\x01"; o+="Total =\n";
  { std::string rs=escposText(money(v.total)); o+=std::string(cols> (int)rs.size()?cols-rs.size():0,' ')+rs+"\n"; }
  o+="\x1b\x45\x00";
  { std::string ls=escposText(L"Recu ")+escposText(money(v.recu)),rs=escposText(L"Monnaie ")+escposText(money(v.monnaie));
    if((int)(ls.size()+rs.size())<cols) o+=ls+std::string(cols-ls.size()-rs.size(),' ')+rs+"\n"; else o+=ls+" "+rs+"\n"; }
  o+="\x1b\x61\x01"; o+=escposText(L"Bienvenue chez SHAWARMA +213 !"); o+="\n";
  o+=escposText(L"Merci de votre visite !"); o+="\n";
  o+=escposText(L"Bon appétit !"); o+="\n\n\n";
  if(kick) o+="\x1b\x70\x00\x19\xfa"; // ESC p drawer kick via DK port
  o+="\x1d\x56\x42\x00"; // partial cut
  return o;
}
static bool printVente(const Vente& v,ws& err){
  int w=toInt(g_db.get(L"largeur_rouleau",L"58"),80);
  bool kick=g_db.get(L"tiroir_mode",L"off")==L"printer";
  return rawToPrinter(g_db.get(L"imprimante"),ticketEscPos(v,w,kick),err);
}
static bool isDrinkLine(const Ligne& l){ ws t=l.nom; for(auto&c:t)c=towlower(c); return t.find(L"canette")!=ws::npos||t.find(L"boisson")!=ws::npos||t.find(L"limonade")!=ws::npos||t.find(L"eau")!=ws::npos||t.find(L"1l")!=ws::npos; }
static std::string kitchenEscPos(const std::vector<Ligne>& lignes,int table,int numero,int widthMm){
  int cols=widthMm<=58?32:48; std::string o="\x1b\x40\x1b\x61\x01\x1b\x45\x01\x1d\x21\x11";
  o+=escposText((table?fmt(L"TABLE %d",table):ws(L"A EMPORTER"))+fmt(L" - Ticket N\u00b0 %d",numero)); o+="\n\x1d\x21\x00\x1b\x45\x00";
  o+=std::string(cols,'-')+"\n\x1b\x61\x00\x1b\x45\x01";
  for(auto&l:lignes){ if(isDrinkLine(l)) continue; o+=escposText(fmt(L"%d x %s",l.qte,l.nom.c_str())); o+="\n";
    if(!l.composition.empty()){ o+=escposText(L"   >> "+l.composition); o+="\n"; } }
  o+="\x1b\x45\x00\n\n\x1d\x56\x42\x00"; return o; }
static bool hasKitchenLines(const std::vector<Ligne>& ls){ for(auto&l:ls) if(!isDrinkLine(l)) return true; return false; }
static bool printKitchen(const std::vector<Ligne>& ls,int table,int numero,ws& err){
  if(!hasKitchenLines(ls)) return true;
  return rawToPrinter(g_db.get(L"imprimante",L"237B"),kitchenEscPos(ls,table,numero,toInt(g_db.get(L"largeur_rouleau",L"58"),58)),err); }
static bool drawerKick(ws& err){
  ws mode=g_db.get(L"tiroir_mode",L"off");
  if(mode==L"off"){ err=L"Tiroir-caisse désactivé dans Réglages."; return false; }
  if(mode==L"manual"){ err=L"Ouverture manuelle : utilisez la clé du tiroir."; return false; }
  if(mode==L"printer"){
    std::string kick="\x1b\x40\x1b\x70\x00\x19\xfa";
    if(!rawToPrinter(g_db.get(L"imprimante"),kick,err)){ err=L"Tiroir non ouvert. "+err+L" (il faut une imprimante ticket 80mm avec port tiroir RJ11/DK)"; return false; }
    return true;
  }
  if(mode==L"com"){
    ws port=L"\\\\.\\"+g_db.get(L"tiroir_com",L"COM1");
    HANDLE h=CreateFileW(port.c_str(),GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
    if(h==INVALID_HANDLE_VALUE){ err=L"Port série introuvable : "+g_db.get(L"tiroir_com",L"COM1"); return false; }
    EscapeCommFunction(h,SETDTR); EscapeCommFunction(h,SETRTS); Sleep(200);
    EscapeCommFunction(h,CLRDTR); EscapeCommFunction(h,CLRRTS); CloseHandle(h); return true;
  }
  err=L"Mode tiroir inconnu."; return false;
}
// ---------- backup (always-on: daily on open + every close, 7 copies, data + photos) ----------
static ws localBackupDir(){ return g_dataDir+L"\\sauvegardes"; }
static ws backupDir(){ ws d=g_db.get(L"dossier_sauvegarde"); return d.empty()?localBackupDir():d; } // optional USB copy
static bool copyDirFiles(const ws& src,const ws& dst){
  if(!fileExists(src)) return true; ensureDir(dst);
  WIN32_FIND_DATAW fd; HANDLE h=FindFirstFileW((src+L"\\*.*").c_str(),&fd);
  if(h==INVALID_HANDLE_VALUE) return true; bool ok=true;
  do{ if(fd.cFileName[0]==L'.') continue;
    if(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY){ if(!copyDirFiles(src+L"\\"+fd.cFileName,dst+L"\\"+fd.cFileName)) ok=false; }
    else if(!CopyFileW((src+L"\\"+fd.cFileName).c_str(),(dst+L"\\"+fd.cFileName).c_str(),FALSE)) ok=false;
  }while(FindNextFileW(h,&fd)); FindClose(h); return ok;
}
static void deleteTree(const ws& dir){
  WIN32_FIND_DATAW fd; HANDLE h=FindFirstFileW((dir+L"\\*.*").c_str(),&fd);
  if(h!=INVALID_HANDLE_VALUE){ do{ if(fd.cFileName[0]==L'.') continue;
      ws f=dir+L"\\"+fd.cFileName;
      if(fd.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY) deleteTree(f); else DeleteFileW(f.c_str());
    }while(FindNextFileW(h,&fd)); FindClose(h); }
  RemoveDirectoryW(dir.c_str());
}
static void rotateBackups(const ws& dir){
  WIN32_FIND_DATAW fd; HANDLE h=FindFirstFileW((dir+L"\\caisse-xp-*").c_str(),&fd);
  std::vector<ws> entries;
  if(h!=INVALID_HANDLE_VALUE){ do{ if(fd.cFileName[0]!=L'.') entries.push_back(fd.cFileName); }while(FindNextFileW(h,&fd)); FindClose(h); }
  std::sort(entries.begin(),entries.end());
  while(entries.size()>7){ ws f=dir+L"\\"+entries[0];
    if(GetFileAttributesW(f.c_str())&FILE_ATTRIBUTE_DIRECTORY) deleteTree(f); else DeleteFileW(f.c_str());
    entries.erase(entries.begin()); }
}
static ws backupStamp(){ time_t t=time(NULL); struct tm* lt=localtime(&t);
  return fmt(L"%04d%02d%02d-%02d%02d%02d",lt->tm_year+1900,lt->tm_mon+1,lt->tm_mday,lt->tm_hour,lt->tm_min,lt->tm_sec); }
// Writes one complete archive folder (caisse-win7.dat + photos\) into dir. Returns archive path or "".
static ws writeArchive(const ws& dir){
  ensureDir(dir); saveDb();
  ws base=L"caisse-xp-"+backupStamp(); ws name=base; int n=1;
  while(fileExists(dir+L"\\"+name)) name=base+fmt(L"-%d",++n);
  ws tmp=dir+L"\\"+name+L".tmp"; deleteTree(tmp); ensureDir(tmp);
  if(!sqliteBackupFile(sqliteFile(),tmp+L"\\caisse-win7.db")){ deleteTree(tmp); return L""; }
  if(!CopyFileW(dataFile().c_str(),(tmp+L"\\caisse-win7.dat").c_str(),FALSE)){ deleteTree(tmp); return L""; }
  copyDirFiles(g_dataDir+L"\\photos",tmp+L"\\photos");
  ws dst=dir+L"\\"+name;
  if(!MoveFileW(tmp.c_str(),dst.c_str())){ deleteTree(tmp); return L""; }
  rotateBackups(dir);
  return dst;
}
static bool doBackup(ws& err){
  // local archive first, always, no configuration needed, cannot be switched off
  ws local=writeArchive(localBackupDir());
  if(local.empty()){ err=L"Sauvegarde locale impossible dans "+localBackupDir(); return false; }
  g_db.set(L"derniere_sauvegarde",todayStr());
  g_db.set(L"derniere_sauvegarde_dt",nowStr());
  g_db.set(L"derniere_sauvegarde_lieu",local);
  saveDb();
  // optional USB/external copy on top; absent USB warns but never blocks
  ws ext=g_db.get(L"dossier_sauvegarde");
  if(!ext.empty()&&ext!=localBackupDir()){
    ws dst=writeArchive(ext);
    if(dst.empty()) err=L"Sauvegarde locale faite. Copie externe impossible vers "+ext+L" (clé USB absente ?) — la vente n'est pas bloquée.";
  }
  return true;
}
static void autoBackupIfNeeded(){ if(g_db.get(L"derniere_sauvegarde")!=todayStr()){ ws e; doBackup(e); } }
// Restore from an archive's caisse-win7.dat (sibling photos\ restored too) or an old .dat backup.
static bool restoreBackupFile(const ws& file,ws& err){
  Db nd; std::string data;
  bool isDb=file.size()>3&&(file.substr(file.size()-3)==L".db"||file.substr(file.size()-3)==L".DB");
  bool loaded=isDb?loadDbFrom(file,nd):(readFileStr(file,data)&&parseDb(data,nd));
  if(!loaded&&!isDb) loaded=loadDbFrom(file,nd); // renamed sqlite file still restores
  if(!loaded){ err=L"Fichier de sauvegarde invalide."; return false; }
  // safety copy of current state first (complete archive, kept aside)
  ws safety=writeArchive(g_dataDir+L"\\avant-restauration");
  (void)safety;
  size_t pos=file.find_last_of(L"\\/");
  ws parent=pos==ws::npos?L"":file.substr(0,pos);
  g_db=nd; saveDb();
  if(!parent.empty()&&fileExists(parent+L"\\photos")){
    deleteTree(g_dataDir+L"\\photos");
    copyDirFiles(parent+L"\\photos",g_dataDir+L"\\photos");
  }
  return true;
}

// ---------- UI state ----------
enum Screen{ SCR_VENTE,SCR_JOURNAL,SCR_PRODUITS,SCR_STOCK,SCR_RAPPORTS,SCR_REGLAGES,SCR_INFO };
static Screen g_screen=SCR_VENTE;
static int g_cat=0,g_selTile=0;
static std::vector<Ligne> g_ticket; static ws g_remiseDetail;
static std::vector<int> g_undo;
static ws g_userName=L"Admin"; static bool g_isAdmin=true;
static int g_table=0,g_ticketNumero=0; static bool g_aTable=false;
static std::vector<HWND> g_controls;
static HFONT g_font=NULL,g_fontB=NULL,g_fontBig=NULL,g_fontSmall=NULL;
static std::map<ws,Bitmap*> g_imgCache;
struct Hit{ RECT r; int action; int arg; };
static std::vector<Hit> g_hits;
enum Act{ A_NONE,A_NAV,A_CAT,A_TILE,A_TILE_PLUS,A_TILE_MINUS,A_QUICK,A_VALIDER,A_ANNULER,A_REMISE,A_ATTENTE,A_ATTENTE_LIST,A_CALC,A_INFO,A_CLOSE,A_THEME };
static HWND g_search=NULL,g_recu=NULL;
static const COLORREF C_BG1=RGB(6,61,52),C_BG2=RGB(10,110,95),C_PANEL=RGB(240,248,245),C_INK=RGB(16,42,38),
  C_ORANGE=RGB(242,109,0),C_ORANGE2=RGB(255,176,102),C_WHITE=RGB(255,255,255),C_MUTED=RGB(90,120,112),C_LINE=RGB(190,215,205);
static Bitmap* loadImg(const ws& rel){
  auto it=g_imgCache.find(rel); if(it!=g_imgCache.end()) return it->second;
  ws path;
  if(rel.find(L"\\")!=ws::npos||rel.find(L":")!=ws::npos) path=rel; // custom photo path
  else path=g_assetsDir+L"\\images\\"+rel;
  Bitmap* b=NULL;
  if(fileExists(path)){ b=new Bitmap(path.c_str()); if(b->GetLastStatus()!=Ok){ delete b; b=NULL; } }
  g_imgCache[rel]=b; return b;
}
static Bitmap* loadIcon(const ws& name){
  ws key=L"icon:"+name; auto it=g_imgCache.find(key); if(it!=g_imgCache.end()) return it->second;
  ws path=g_assetsDir+L"\\icons\\"+name; Bitmap* b=NULL;
  if(fileExists(path)){ b=new Bitmap(path.c_str()); if(b->GetLastStatus()!=Ok){ delete b; b=NULL; } }
  g_imgCache[key]=b; return b;
}
static void roundRect(Graphics& g,const RectF& r,float rad,Brush* fill,Pen* pen){
  GraphicsPath p; float d=rad*2;
  p.AddArc(r.X,r.Y,d,d,180,90); p.AddArc(r.X+r.Width-d,r.Y,d,d,270,90);
  p.AddArc(r.X+r.Width-d,r.Y+r.Height-d,d,d,0,90); p.AddArc(r.X,r.Y+r.Height-d,d,d,90,90); p.CloseFigure();
  if(fill) g.FillPath(fill,&p); if(pen) g.DrawPath(pen,&p);
}
static void drawTextC(Graphics& g,const ws& s,Font* f,const RectF& r,Color col,bool center=false,bool right=false){
  SolidBrush br(col); StringFormat sf; sf.SetTrimming(StringTrimmingEllipsisCharacter);
  sf.SetAlignment(center?StringAlignmentCenter:(right?StringAlignmentFar:StringAlignmentNear));
  sf.SetLineAlignment(StringAlignmentCenter);
  g.DrawString(s.c_str(),-1,f,r,&sf,&br);
}
static void drawTextWrap(Graphics& g,const ws& s,Font* f,const RectF& r,Color col){
  SolidBrush br(col); StringFormat sf; sf.SetTrimming(StringTrimmingEllipsisCharacter);
  sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentNear);
  g.DrawString(s.c_str(),-1,f,r,&sf,&br);
}
static Font* gF(float sz,bool bold=false,bool semi=false){
  static std::map<int,Font*> cache; int key=(int)(sz*10)+(bold?10000:0)+(semi?20000:0);
  auto it=cache.find(key); if(it!=cache.end()) return it->second;
  const wchar_t* fam=bold?L"Inter":(semi?L"Inter SemiBold":L"Inter");
  Font* f=new Font(fam,sz,bold?FontStyleBold:FontStyleRegular,UnitPixel);
  if(f->GetLastStatus()!=Ok){ delete f; f=new Font(L"Tahoma",sz,bold?FontStyleBold:FontStyleRegular,UnitPixel); }
  cache[key]=f; return f;
}
static void addHit(int x,int y,int w,int h,int action,int arg){ Hit ht; ht.r.left=x;ht.r.top=y;ht.r.right=x+w;ht.r.bottom=y+h;ht.action=action;ht.arg=arg; g_hits.push_back(ht); }
static HWND mkCtrl(const wchar_t* cls,const ws& text,int x,int y,int w,int h,DWORD style,int id){
  HWND c=CreateWindowExW(0,cls,text.c_str(),WS_CHILD|WS_VISIBLE|style,x,y,w,h,g_hwnd,(HMENU)(INT_PTR)id,g_hInst,NULL);
  SendMessageW(c,WM_SETFONT,(WPARAM)g_font,TRUE); g_controls.push_back(c); return c;
}
static HWND mkBtn(const ws& t,int x,int y,int w,int h,int id){ return mkCtrl(L"BUTTON",t,x,y,w,h,BS_PUSHBUTTON|WS_TABSTOP,id); }
static HWND mkEdit(const ws& t,int x,int y,int w,int h,int id,DWORD extra=0){ return mkCtrl(L"EDIT",t,x,y,w,h,WS_BORDER|ES_AUTOHSCROLL|WS_TABSTOP|extra,id); }
static HWND mkLabel(const ws& t,int x,int y,int w,int h){ HWND c=mkCtrl(L"STATIC",t,x,y,w,h,SS_LEFT,0); return c; }
static ws ctrlText(HWND c){ wchar_t b[1024]; GetWindowTextW(c,b,1023); return b; }
static void clearControls(){ for(HWND c:g_controls) DestroyWindow(c); g_controls.clear(); g_search=NULL; g_recu=NULL; }

// ---------- clavier tactile alphabétique (AZERTY) + démarrage Windows ----------
static void onCommand(int id,int code,HWND ctrl);
static const int ID_KB_OPEN=3000, ID_KB_KEY=6000;
struct KbKey{ ws label; ws insert; int weight; int kind; }; // kind: 0 texte,1 retour,2 maj,3 espace,4 entrée,5 fermer
static wchar_t kbShiftChar(wchar_t c){
  switch(c){ case L'é':return L'É'; case L'è':return L'È'; case L'à':return L'À';
    case L'ç':return L'Ç'; case L'ù':return L'Ù'; default:return (wchar_t)towupper(c); }
}
static ws kbInsertText(ws s,size_t caret,const ws& ins){ if(caret>s.size())caret=s.size(); s.insert(caret,ins); return s; }
static ws kbBackspaceText(ws s,size_t caret){ if(caret>0&&caret<=s.size()) s.erase(caret-1,1); return s; }
static std::vector<std::vector<KbKey> > kbRows(){
  std::vector<std::vector<KbKey> > rows;
  std::vector<KbKey> r;
  const wchar_t* nums=L"1234567890";
  for(int i=0;nums[i];i++){ KbKey k; k.label=ws(1,nums[i]); k.insert=k.label; k.weight=1; k.kind=0; r.push_back(k); }
  { KbKey k; k.label=L"Effacer"; k.weight=2; k.kind=1; r.push_back(k); } rows.push_back(r); r.clear();
  const wchar_t* lines[3]={L"azertyuiop",L"qsdfghjklm",L"wxcvbn"};
  for(int li=0;li<3;li++){
    if(li==2){ KbKey k; k.label=L"Maj"; k.weight=2; k.kind=2; r.push_back(k); }
    for(int i=0;lines[li][i];i++){ KbKey k; k.label=ws(1,lines[li][i]); k.insert=k.label; k.weight=1; k.kind=0; r.push_back(k); }
    if(li==2){ const wchar_t* sym=L"'-+×"; for(int i=0;sym[i];i++){ KbKey k; k.label=ws(1,sym[i]); k.insert=k.label; k.weight=1; k.kind=0; r.push_back(k); } }
    rows.push_back(r); r.clear();
  }
  const wchar_t* acc=L"éèàçù,.";
  for(int i=0;acc[i];i++){ KbKey k; k.label=ws(1,acc[i]); k.insert=k.label; k.weight=1; k.kind=0; r.push_back(k); }
  { KbKey k; k.label=L"Espace"; k.insert=L" "; k.weight=4; k.kind=3; r.push_back(k); }
  { KbKey k; k.label=L"Entrée"; k.weight=2; k.kind=4; r.push_back(k); }
  { KbKey k; k.label=L"Fermer"; k.weight=2; k.kind=5; r.push_back(k); }
  rows.push_back(r);
  return rows;
}
static HWND g_kbTarget=NULL; static int g_kbTargetId=0; static bool g_kbMultiline=false; static bool g_kbShift=false;
static std::vector<HWND> g_kbControls; static std::vector<KbKey> g_kbKeys;
static std::vector<HWND> g_kbKeyBtns;
static bool g_kbMoved=false; static RECT g_kbMovedFrom={0,0,0,0}; static HWND g_kbMovedBtn=NULL; static RECT g_kbMovedBtnFrom={0,0,0,0};
static ws kbDisplayLabel(const KbKey& k){
  if(k.kind==2) return g_kbShift?ws(L"MAJ"):ws(L"Maj");
  if(k.kind==0&&k.label.size()==1&&iswalpha(k.label[0]))
    return ws(1,g_kbShift?kbShiftChar(k.label[0]):(wchar_t)towlower(k.label[0]));
  return k.label;
}
static void closeKb(bool refocus=true){
  for(HWND c:g_kbControls) if(IsWindow(c)) DestroyWindow(c);
  g_kbControls.clear(); g_kbKeys.clear(); g_kbKeyBtns.clear();
  if(g_kbMoved&&g_kbTarget&&IsWindow(g_kbTarget))
    MoveWindow(g_kbTarget,g_kbMovedFrom.left,g_kbMovedFrom.top,
      g_kbMovedFrom.right-g_kbMovedFrom.left,g_kbMovedFrom.bottom-g_kbMovedFrom.top,TRUE);
  if(g_kbMoved&&g_kbMovedBtn&&IsWindow(g_kbMovedBtn))
    MoveWindow(g_kbMovedBtn,g_kbMovedBtnFrom.left,g_kbMovedBtnFrom.top,
      g_kbMovedBtnFrom.right-g_kbMovedBtnFrom.left,g_kbMovedBtnFrom.bottom-g_kbMovedBtnFrom.top,TRUE);
  g_kbMoved=false; g_kbMovedBtn=NULL;
  HWND t=g_kbTarget; g_kbTarget=NULL; g_kbTargetId=0; g_kbShift=false;
  if(refocus&&t&&IsWindow(t)) SetFocus(t);
  if(g_hwnd) InvalidateRect(g_hwnd,NULL,FALSE);
}
static void openKb(HWND target,int targetId){
  closeKb(false);
  if(!target||!IsWindow(target)||!IsWindowEnabled(target)) return;
  g_kbTarget=target; g_kbTargetId=targetId; g_kbShift=false;
  g_kbMultiline=(GetWindowLongPtrW(target,GWL_STYLE)&ES_MULTILINE)!=0;
  RECT rc; GetClientRect(g_hwnd,&rc); int W=rc.right,H=rc.bottom;
  int panelH=252, panelY=H-panelH, panelX=132;
  int panelW=(g_screen==SCR_VENTE)?(W-panelX-(W<1100?288:316)):(W-panelX-16);
  if(panelW<420) panelW=W-panelX-16;
  // ne jamais couvrir le champ édité : on le remonte au-dessus du clavier si besoin
  RECT tr; GetWindowRect(target,&tr); POINT tl={tr.left,tr.top}, br={tr.right,tr.bottom};
  ScreenToClient(g_hwnd,&tl); ScreenToClient(g_hwnd,&br);
  if(br.y>panelY-6){
    g_kbMoved=true; g_kbMovedFrom.left=tl.x; g_kbMovedFrom.top=tl.y;
    g_kbMovedFrom.right=br.x; g_kbMovedFrom.bottom=br.y;
    int nh=br.y-tl.y; MoveWindow(target,tl.x,panelY-nh-8,br.x-tl.x,nh,TRUE);
    HWND ab=GetDlgItem(g_hwnd,ID_KB_OPEN+targetId);
    if(ab){ RECT ar; GetWindowRect(ab,&ar); POINT a1={ar.left,ar.top},a2={ar.right,ar.bottom};
      ScreenToClient(g_hwnd,&a1); ScreenToClient(g_hwnd,&a2);
      g_kbMovedBtn=ab; g_kbMovedBtnFrom.left=a1.x; g_kbMovedBtnFrom.top=a1.y;
      g_kbMovedBtnFrom.right=a2.x; g_kbMovedBtnFrom.bottom=a2.y;
      MoveWindow(ab,a1.x,panelY-nh-8,a2.x-a1.x,a2.y-a1.y,TRUE); }
  }
  HWND bg=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_WHITERECT,
    panelX,panelY,panelW,panelH,g_hwnd,NULL,g_hInst,NULL);
  g_kbControls.push_back(bg);
  std::vector<std::vector<KbKey> > rows=kbRows();
  int pad=6,gap=4; int keyH=(panelH-pad*2-gap*4)/5;
  int idx=0;
  for(size_t ri=0;ri<rows.size();ri++){
    int totalW=0; for(auto&k:rows[ri]) totalW+=k.weight;
    int unit=(panelW-pad*2-gap*((int)rows[ri].size()-1))/totalW;
    int x=panelX+pad, y=panelY+pad+(int)ri*(keyH+gap);
    for(size_t ki=0;ki<rows[ri].size();ki++){
      KbKey k=rows[ri][ki]; int kw=unit*k.weight;
      if(ki+1==rows[ri].size()) kw=panelX+panelW-pad-x;
      HWND b=CreateWindowExW(0,L"BUTTON",kbDisplayLabel(k).c_str(),
        WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON|WS_TABSTOP,x,y,kw,keyH,
        g_hwnd,(HMENU)(INT_PTR)(ID_KB_KEY+idx),g_hInst,NULL);
      SendMessageW(b,WM_SETFONT,(WPARAM)g_fontB,TRUE);
      g_kbControls.push_back(b); g_kbKeys.push_back(k); g_kbKeyBtns.push_back(b);
      idx++; x+=kw+gap;
    }
  }
  SetFocus(target);
}
static void kbRelabel(){
  for(size_t i=0;i<g_kbKeys.size()&&i<g_kbKeyBtns.size();i++)
    SetWindowTextW(g_kbKeyBtns[i],kbDisplayLabel(g_kbKeys[i]).c_str());
}
static void kbInsertInto(HWND edit,const ws& ins){
  SendMessageW(edit,EM_REPLACESEL,TRUE,(LPARAM)ins.c_str());
}
static void kbBackspace(HWND edit){
  DWORD a=0,b=0; SendMessageW(edit,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
  if(a==b&&a>0) SendMessageW(edit,EM_SETSEL,a-1,a);
  SendMessageW(edit,EM_REPLACESEL,TRUE,(LPARAM)L"");
}
static void kbPress(int idx){
  if(idx<0||idx>=(int)g_kbKeys.size()||!g_kbTarget||!IsWindow(g_kbTarget)) return;
  KbKey k=g_kbKeys[idx];
  if(k.kind==5){ closeKb(true); return; }
  if(k.kind==2){ g_kbShift=!g_kbShift; kbRelabel(); SetFocus(g_kbTarget); return; }
  if(k.kind==4){ if(g_kbMultiline){ kbInsertInto(g_kbTarget,L"\r\n"); }
    else { int tid=g_kbTargetId; HWND t=g_kbTarget; closeKb(true);
      if(tid) onCommand(tid,EN_CHANGE,t); return; } }
  else if(k.kind==1) kbBackspace(g_kbTarget);
  else { ws ins=k.insert;
    if(g_kbShift&&ins.size()==1&&iswalpha(ins[0])) ins=ws(1,kbShiftChar(ins[0]));
    kbInsertInto(g_kbTarget,ins); }
  if(g_kbTargetId) onCommand(g_kbTargetId,EN_CHANGE,g_kbTarget);
  SetFocus(g_kbTarget);
}
static HWND mkKbBtn(int fieldId,int x,int y,int w,int h){
  HWND b=mkBtn(L"ABC",x,y,w,h,ID_KB_OPEN+fieldId);
  SendMessageW(b,WM_SETFONT,(WPARAM)g_fontB,TRUE); return b;
}
// démarrage automatique avec Windows : raccourci dans le dossier Démarrage commun.
// Le marqueur autostart-off (données) mémorise le choix « non » pour les mises à jour.
static ws g_startupDir;
static ws startupDir(){
  if(!g_startupDir.empty()) return g_startupDir;
  wchar_t p[MAX_PATH]={0};
  if(SHGetFolderPathW(NULL,CSIDL_COMMON_STARTUP,NULL,0,p)==S_OK) return p;
  if(SHGetFolderPathW(NULL,CSIDL_STARTUP,NULL,0,p)==S_OK) return p;
  return L"";
}
static ws autostartLink(){ return startupDir()+L"\\Caisse Shawarma +213 Win7.lnk"; }
static ws autostartMarker(){ return g_dataDir+L"\\autostart-off"; }
static bool autostartEnabled(){ return !startupDir().empty()&&fileExists(autostartLink()); }
static bool setAutostart(bool on,ws& err){
  if(!on){
    if(!startupDir().empty()) DeleteFileW(autostartLink().c_str());
    ensureDir(g_dataDir);
    if(!writeFileAtomic(autostartMarker(),"off\n")){ err=L"Impossible d'enregistrer le choix de démarrage."; return false; }
    return !autostartEnabled();
  }
  if(startupDir().empty()){ err=L"Dossier Démarrage de Windows introuvable."; return false; }
  ensureDir(startupDir());
  DeleteFileW(autostartMarker().c_str());
  HRESULT hrCo=CoInitialize(NULL);
  IShellLinkW* sl=NULL;
  HRESULT hr=CoCreateInstance(CLSID_ShellLink,NULL,CLSCTX_INPROC_SERVER,IID_IShellLinkW,(void**)&sl);
  if(SUCCEEDED(hr)&&sl){
    ws exe=g_exeDir+L"\\Caisse-Shawarma-213-Win7.exe";
    sl->SetPath(exe.c_str()); sl->SetWorkingDirectory(g_exeDir.c_str());
    sl->SetDescription(L"Caisse Shawarma +213 — Édition Windows 7 SP1 32-bit");
    IPersistFile* pf=NULL;
    hr=sl->QueryInterface(IID_IPersistFile,(void**)&pf);
    if(SUCCEEDED(hr)&&pf){ hr=pf->Save(autostartLink().c_str(),TRUE); pf->Release(); }
    sl->Release();
  }
  if(SUCCEEDED(hrCo)) CoUninitialize();
  if(FAILED(hr)||!autostartEnabled()){
    err=L"Impossible de créer le raccourci de démarrage.\nVérifiez que vous êtes connecté avec un compte administrateur.";
    return false;
  }
  return true;
}

static void bigMsg(const ws& s,const ws& title);
static bool bigConfirm(const ws& s);
static bool promptKeypad(const ws& title,const ws& initial,bool allowPercent,ws& out);
static void msg(const ws& s,const wchar_t* title=L"Caisse Shawarma +213"){ bigMsg(s,title); }
static bool confirm(const ws& s){ return bigConfirm(s); }

// ---------- ticket logic ----------
static int ticketBrut(){ return lignesTotal(g_ticket); }
static int ticketRemise(){ return remiseCalc(ticketBrut(),g_remiseDetail); }
static int ticketTotal(){ return ticketBrut()-ticketRemise(); }
static void syncRecuEnabled(); // defined after the vente controls (IDs known there)
static void saveCurrentTable(){
  if(!g_aTable||g_table<1||g_table>8) return; int i=g_table-1;
  if(g_ticket.empty()){ g_db.tableOcc[i]=false; g_db.tables[i]=Attente(); }
  else { Attente a; a.table=g_table; a.numero=g_ticketNumero; a.total=0; a.remiseDetail=g_remiseDetail; a.lignes=g_ticket; a.dateHeure=nowStr(); g_db.tables[i]=a; g_db.tableOcc[i]=true; }
  saveDb();
}
static void ticketAdd(Produit* p){
  if(!p) return;
  ws nom=p->nom, comp=p->composition; int prix=p->prix;
  bool tacos=(p->nom==L"Tacos shawarma"||p->nom==L"Tacos crispy"||p->nom==L"Tacos mixte");
  if(tacos){ int m=p->prix,l=p->nom==L"Tacos mixte"?850:650,xl=p->nom==L"Tacos mixte"?1000:800; ws v;
    if(!promptKeypad(fmt(L"%s — 1=M %d  2=L %d  3=XL %d",p->nom.c_str(),m,l,xl),L"1",false,v)) return;
    int c=toInt(v,1); if(c==2){nom+=L" (L)";prix=l;} else if(c==3){nom+=L" (XL)";prix=xl;} else nom+=L" (M)"; }
  if(p->categorie==1){ ws v; if(!promptKeypad(L"Poutine — 1=Frites  2=Riz",L"1",false,v)) return;
    comp=(toInt(v,1)==2?L"Riz":L"Frites"); }
  if(!g_ticketNumero) g_ticketNumero=g_db.nextTicket++;
  bool found=false;
  for(auto&l:g_ticket) if(l.nom==nom&&l.prix==prix&&l.composition==comp){ l.qte++; found=true; break; }
  if(!found){ Ligne l; l.produitId=p->id; l.nom=nom; l.prix=prix; l.qte=1; l.composition=comp; g_ticket.push_back(l); }
  g_undo.push_back(p->id); syncRecuEnabled(); saveCurrentTable();
}
static void ticketRemoveOne(int prodId){
  for(size_t i=0;i<g_ticket.size();i++) if(g_ticket[i].produitId==prodId){ if(--g_ticket[i].qte<=0) g_ticket.erase(g_ticket.begin()+i); break; }
  syncRecuEnabled();
}
static void ticketClear(){ g_ticket.clear(); g_remiseDetail.clear(); g_undo.clear(); g_ticketNumero=0; if(g_recu) SetWindowTextW(g_recu,L""); syncRecuEnabled(); }
static std::vector<Produit*> visibleProduits(){
  std::vector<Produit*> out; ws q=g_search?trim(ctrlText(g_search)):L"";
  std::vector<Produit> sorted=g_db.produits;
  std::sort(sorted.begin(),sorted.end(),[](const Produit&a,const Produit&b){ return a.ordre<b.ordre; });
  for(auto&p:sorted){ if(!p.actif) continue;
    if(!q.empty()){ if(containsCI(p.nom,q)) out.push_back(g_db.prodById(p.id)); }
    else if(p.categorie==g_cat) out.push_back(g_db.prodById(p.id)); }
  return out;
}
static void validerVente(){
  if(g_db.get(L"jour_cloture")==todayStr()){ msg(L"Journée clôturée. L'Admin doit rouvrir depuis le Journal."); return; }
  if(g_ticket.empty()){ msg(L"Le ticket est vide."); return; }
  int total=ticketTotal(); int recu=0;
  if(!recuResolve(total,g_recu?ctrlText(g_recu):ws(L""),recu)){
    msg(fmt(L"Montant reçu insuffisant : total %s.",money(total).c_str())); if(g_recu)SetFocus(g_recu); return; }
  Vente v; v.id=g_db.nextVente++; v.numero=g_ticketNumero?g_ticketNumero:g_db.nextTicket++; v.table=g_aTable?g_table:0; v.dateHeure=nowStr(); v.vendeur=g_userName; v.total=total; v.recu=recu;
  v.monnaie=monnaieCalc(total,recu); v.remise=ticketRemise(); v.remiseDetail=g_remiseDetail; v.lignes=g_ticket;
  g_db.ventes.push_back(v); saveDb();
  ws warn;
  if(g_db.get(L"impression_active",L"0")==L"1"){ ws e; if(!printVente(v,e)) warn=L"\nImpression : "+e; }
  else if(g_db.get(L"tiroir_mode",L"off")==L"printer"||g_db.get(L"tiroir_mode",L"off")==L"com"){ ws e; if(!drawerKick(e)) warn=L"\nTiroir : "+e; }
  int monnaie=v.monnaie; int paidTable=v.table; ticketClear(); if(paidTable>=1&&paidTable<=8){ g_db.tableOcc[paidTable-1]=false; g_db.tables[paidTable-1]=Attente(); saveDb(); }
  msg(fmt(L"Vente enregistrée.\nMonnaie à rendre : %s%s",money(monnaie).c_str(),warn.c_str()));
  InvalidateRect(g_hwnd,NULL,FALSE);
}
static void mettreEnAttente(){
  if(g_ticket.empty()){ msg(L"Le ticket est vide."); return; }
  Attente a; a.id=g_db.nextAtt++; a.dateHeure=nowStr(); a.total=ticketTotal(); a.remise=ticketRemise();
  a.remiseDetail=g_remiseDetail; a.numero=g_ticketNumero; a.table=g_aTable?g_table:0; a.lignes=g_ticket; g_db.attentes.push_back(a); saveDb(); ticketClear();
  InvalidateRect(g_hwnd,NULL,FALSE);
}

// ---------- painting ----------
static void paintHeaderSidebar(Graphics& g,int W,int H){
  bool nuit=g_db.get(L"theme",L"jour")==L"nuit";
  LinearGradientBrush bg(RectF(0,0,(float)W,(float)H),nuit?Color(255,10,62,45):Color(255,245,250,247),nuit?Color(255,16,80,58):Color(255,225,242,233),LinearGradientModeForwardDiagonal);
  g.FillRectangle(&bg,0,0,W,H);
  // soft orange glow top-right (pre-rendered look, no blur)
  SolidBrush glow(Color(60,242,109,0)); g.FillEllipse(&glow,RectF((float)W-420,-220,560,360));
  SolidBrush glow2(Color(40,64,224,208)); g.FillEllipse(&glow2,RectF(-160,(float)H-260,420,340));
  // header
  Bitmap* icon=loadImg(L"caisse-icon.png");
  if(icon) g.DrawImage(icon,RectF(10,6,44,44));
  drawTextC(g,L"SHAWARMA +213",gF(20,true),RectF(62,4,320,28),nuit?Color(255,255,255,255):Color(255,16,42,38));
  drawTextC(g,L"0552568615",gF(12),RectF(62,30,320,20),nuit?Color(255,190,230,215):Color(255,90,120,112));
  time_t t=time(NULL); struct tm* lt=localtime(&t);
  ws clock=fmt(L"%02d:%02d:%02d   %02d/%02d/%04d   %s",lt->tm_hour,lt->tm_min,lt->tm_sec,lt->tm_mday,lt->tm_mon+1,lt->tm_year+1900,g_userName.c_str());
  drawTextC(g,fmt(L"%s  %s",nuit?L"☀ [──●] ☾":L"☀ [○──] ☾",clock.c_str()),gF(15,false,true),RectF((float)W-516,14,440,28),nuit?Color(255,255,255,255):Color(255,16,42,38),false,true); addHit(W-516,6,120,44,A_THEME,0);
  // bouton fermer toujours visible (tactile), en haut a droite
  { RectF r((float)W-56,6,48,44);
    LinearGradientBrush rb(r,Color(255,255,120,90),Color(255,200,40,30),LinearGradientModeVertical);
    Pen rp(Color(160,255,255,255),1); roundRect(g,r,12,&rb,&rp);
    Pen xp(Color(255,255,255,255),4); xp.SetStartCap(LineCapRound); xp.SetEndCap(LineCapRound);
    g.DrawLine(&xp,r.X+15,r.Y+13,r.X+33,r.Y+31);
    g.DrawLine(&xp,r.X+33,r.Y+13,r.X+15,r.Y+31);
    addHit(W-56,6,48,44,A_CLOSE,0); }
  // sidebar
  struct Nav{ const wchar_t* label; const wchar_t* icon; Screen scr; };
  static const Nav navs[]={{L"Vente",L"vente.png",SCR_VENTE},{L"Journal",L"journal.png",SCR_JOURNAL},
    {L"Produits",L"produits.png",SCR_PRODUITS},{L"Stock",L"stock.png",SCR_STOCK},
    {L"Rapports",L"rapport.png",SCR_RAPPORTS},{L"Réglages",L"reglages.png",SCR_REGLAGES}};
  int y=66;
  for(int i=0;i<6;i++){
    bool active=g_screen==navs[i].scr;
    RectF r(8,(float)y,116,54);
    if(active){ LinearGradientBrush ob(r,Color(255,255,176,102),Color(255,242,109,0),LinearGradientModeVertical); roundRect(g,r,14,&ob,NULL); }
    else { SolidBrush sb(Color(70,255,255,255)); Pen pen(Color(90,255,255,255),1); roundRect(g,r,14,&sb,&pen); }
    Bitmap* ic=loadIcon(navs[i].icon); if(ic) g.DrawImage(ic,RectF(16,(float)y+11,32,32));
    drawTextC(g,navs[i].label,gF(14,false,true),RectF(52,(float)y,70,54),(active||nuit)?Color(255,255,255,255):Color(255,16,42,38));
    addHit(8,y,116,54,A_NAV,(int)navs[i].scr); y+=62;
  }
  // calculatrice + info at bottom
  int by=H-122;
  { RectF r(8,(float)by,116,54); SolidBrush sb(Color(70,255,255,255)); Pen pen(Color(90,255,255,255),1); roundRect(g,r,14,&sb,&pen);
    Bitmap* ic=loadIcon(L"calcul.png"); if(ic) g.DrawImage(ic,RectF(16,(float)by+11,32,32));
    drawTextC(g,L"Calcul.",gF(14,false,true),RectF(52,(float)by,70,54),Color(255,255,255,255));
    addHit(8,by,116,54,A_CALC,0); }
  by+=62;
  { RectF r(8,(float)by,116,54); bool active=g_screen==SCR_INFO;
    if(active){ LinearGradientBrush ob(r,Color(255,255,176,102),Color(255,242,109,0),LinearGradientModeVertical); roundRect(g,r,14,&ob,NULL); }
    else { SolidBrush sb(Color(70,255,255,255)); Pen pen(Color(90,255,255,255),1); roundRect(g,r,14,&sb,&pen); }
    Bitmap* ic=loadIcon(L"info.png"); if(ic) g.DrawImage(ic,RectF(16,(float)by+11,32,32));
    drawTextC(g,L"Info",gF(14,false,true),RectF(52,(float)by,70,54),Color(255,255,255,255));
    addHit(8,by,116,54,A_INFO,0); }
}
static void paintVente(Graphics& g,int W,int H){
  int cx=132,cy=58; int ticketW=300; if(W<1100) ticketW=272;
  int gridW=W-cx-ticketW-18;
  // categories
  static const wchar_t* catIcons[5]={L"cat-sandwichs.png",L"cat-poutines.png",L"cat-plats.png",L"cat-boissons.png",L"cat-pack.png"};
  static const wchar_t* catShort[5]={L"Sandwichs",L"Poutines",L"Box & Plats",L"Suppléments",L"Pack & Promo"};
  int catY=cy, catH=54; int cw=(gridW-36)/5;
  ws q=g_search?trim(ctrlText(g_search)):L"";
  for(int i=0;i<5;i++){ int x=cx+6+i*(cw+6); RectF r((float)x,(float)catY,(float)cw,(float)catH);
    bool active=(i==g_cat&&q.empty());
    if(active){ LinearGradientBrush ob(r,Color(255,255,176,102),Color(255,242,109,0),LinearGradientModeVertical); roundRect(g,r,16,&ob,NULL); }
    else { SolidBrush sb(Color(200,240,248,245)); Pen pen(Color(120,255,255,255),1); roundRect(g,r,16,&sb,&pen); }
    Bitmap* ic=loadIcon(catIcons[i]); if(ic) g.DrawImage(ic,RectF((float)x+4,(float)catY+10,26,26));
    drawTextWrap(g,catShort[i],gF(cw>150?13:11,false,true),RectF((float)x+32,(float)catY+16,(float)cw-34,24),
      active?Color(255,255,255,255):Color(255,16,42,38));
    addHit(x,catY,cw,catH,A_CAT,i);
  }
  // grid
  std::vector<Produit*> prods=visibleProduits();
  if(g_selTile>=(int)prods.size()) g_selTile=prods.empty()?0:(int)prods.size()-1;
  if(g_selTile<0) g_selTile=0;
  int cols=4; int gap=10; int tileW=(gridW-12-(cols-1)*gap)/cols;
  int rows=(int)((prods.size()+cols-1)/cols); if(rows<1)rows=1;
  int availH=H-(catY+catH+12)-8-(g_aTable?92:0); int tileH=(availH-(rows-1)*gap)/rows;
  if(tileH>tileW+70) tileH=tileW+70; if(tileH<110) tileH=110;
  int gy=catY+catH+10;
  for(size_t i=0;i<prods.size();i++){
    Produit* p=prods[i]; int col=i%cols,row=i/cols;
    int x=cx+6+col*(tileW+gap), y=gy+row*(tileH+gap);
    if(y+tileH>H-2) continue;
    RectF r((float)x,(float)y,(float)tileW,(float)tileH);
    SolidBrush card(Color(242,250,252,251));
    Pen border(i==(size_t)g_selTile?Color(255,242,109,0):Color(160,190,215,205),i==(size_t)g_selTile?3.0f:1.0f);
    roundRect(g,r,16,&card,&border);
    bool hasComp=!p->composition.empty();
    int imgH=tileH-(hasComp?104:62); if(imgH<36)imgH=36;
    Bitmap* bm=p->image.empty()?NULL:loadImg(p->image);
    if(!bm&&p->categorie==4) bm=loadIcon(L"cat-pack.png");
    if(bm){ GraphicsPath clip; RectF ir((float)x+5,(float)y+5,(float)tileW-10,(float)imgH);
      float rad=12,d=rad*2; clip.AddArc(ir.X,ir.Y,d,d,180,90); clip.AddArc(ir.X+ir.Width-d,ir.Y,d,d,270,90);
      clip.AddArc(ir.X+ir.Width-d,ir.Y+ir.Height-d,d,d,0,90); clip.AddArc(ir.X,ir.Y+ir.Height-d,d,d,90,90); clip.CloseFigure();
      Region old; g.GetClip(&old); g.SetClip(&clip);
      // cover-fit
      float bw=(float)bm->GetWidth(),bh=(float)bm->GetHeight();
      float scale=std::max(ir.Width/bw,ir.Height/bh); float dw=bw*scale,dh=bh*scale;
      g.DrawImage(bm,RectF(ir.X+(ir.Width-dw)/2,ir.Y+(ir.Height-dh)/2,dw,dh));
      g.SetClip(&old);
    }
    drawTextC(g,p->nom,gF(13,false,true),RectF((float)x+6,(float)y+imgH+5,(float)tileW-12,26),Color(255,16,42,38),true);
    if(hasComp) drawTextWrap(g,p->composition,gF(10),RectF((float)x+6,(float)y+imgH+30,(float)tileW-12,44),Color(255,90,120,112));
    RectF pill((float)x+tileW/2-52,(float)y+tileH-28,104,23);
    LinearGradientBrush ob(pill,Color(255,255,176,102),Color(255,242,109,0),LinearGradientModeVertical);
    roundRect(g,pill,11,&ob,NULL);
    drawTextC(g,money(p->prix),gF(14,true),pill,Color(255,255,255,255),true);
    addHit(x,y,tileW,tileH,A_TILE,p->id);
  }
  if(prods.empty()) drawTextWrap(g,(g_cat==4&&q.empty())?L"Aucun pack pour le moment — ajoutez-en depuis Produits":L"Aucun produit",
    gF(16),RectF((float)cx+10,(float)gy+40,(float)gridW-20,60),Color(255,255,255,255));
  // ticket panel
  int tx=W-ticketW-8, ty=cy; int th=H-ty-8;
  RectF tr((float)tx,(float)ty,(float)ticketW,(float)th);
  SolidBrush panel(Color(248,255,255,255)); Pen pp(Color(140,255,255,255),1); roundRect(g,tr,18,&panel,&pp);
  drawTextC(g,g_aTable?fmt(L"Ticket — TABLE %d",g_table):ws(L"Ticket — À emporter"),gF(15,true),RectF((float)tx+14,(float)ty+40,(float)ticketW-28,24),Color(255,16,42,38));
  int ly=ty+70;
  if(g_ticket.empty()) drawTextC(g,L"Touchez un produit pour l'ajouter",gF(12),RectF((float)tx+14,(float)ly,(float)ticketW-28,24),Color(255,90,120,112),true);
  for(auto&l:g_ticket){
    if(ly>ty+th-246) break;
    drawTextC(g,fmt(L"%d × %s",l.qte,l.nom.c_str()),gF(13,false,true),RectF((float)tx+12,(float)ly,(float)ticketW-196,24),Color(255,16,42,38));
    if(!l.composition.empty()) drawTextWrap(g,l.composition,gF(10),RectF((float)tx+12,(float)ly+22,(float)ticketW-110,26),Color(255,90,120,112));
    drawTextC(g,money(l.prix*l.qte),gF(13,true),RectF((float)tx+ticketW-180,(float)ly,80,24),Color(255,16,42,38),false,true);
    // - / + buttons
    RectF rm((float)tx+ticketW-96,(float)ly-4,44,34), rp((float)tx+ticketW-48,(float)ly-4,44,34);
    SolidBrush sb(Color(255,226,240,233)); Pen pen(Color(255,190,215,205),1);
    roundRect(g,rm,8,&sb,&pen); roundRect(g,rp,8,&sb,&pen);
    drawTextC(g,L"−",gF(16,true),rm,Color(255,16,42,38),true);
    drawTextC(g,L"+",gF(16,true),rp,Color(255,242,109,0),true);
    addHit(tx+ticketW-96,ly-4,44,34,A_TILE_MINUS,(int)(&l-&g_ticket[0]));
    addHit(tx+ticketW-48,ly-4,44,34,A_TILE_PLUS,(int)(&l-&g_ticket[0]));
    ly+=l.composition.empty()?40:56;
  }
  int by=ty+th-232;
  Pen line(Color(255,190,215,205),1); g.DrawLine(&line,tx+12,by,tx+ticketW-12,by); by+=6;
  if(ticketRemise()>0){ drawTextC(g,L"Remise "+g_remiseDetail,gF(13),RectF((float)tx+12,(float)by,160,22),Color(255,90,120,112));
    drawTextC(g,L"-"+money(ticketRemise()),gF(13,true),RectF((float)tx+ticketW-140,(float)by,128,22),Color(255,242,109,0),false,true); by+=24; }
  drawTextC(g,L"Total =",gF(16,true),RectF((float)tx+12,(float)by,110,24),Color(255,16,42,38)); by+=24;
  drawTextC(g,money(ticketTotal()),gF(24,true),RectF((float)tx+ticketW-180,(float)by-4,168,34),Color(255,242,109,0),false,true);
  int recu=g_recu?toInt(ctrlText(g_recu),0):0;
  drawTextC(g,L"Monnaie",gF(13),RectF((float)tx+12,(float)by+34,110,22),Color(255,90,120,112));
  drawTextC(g,money(monnaieCalc(ticketTotal(),recu)),gF(16,true),RectF((float)tx+ticketW-180,(float)by+32,168,26),Color(255,10,110,95),false,true);
}
static void paintInfo(Graphics& g,int W,int H){
  int cx=132; RectF r((float)cx+30,80,(float)W-cx-60,(float)H-140);
  SolidBrush panel(Color(240,250,252,251)); roundRect(g,r,22,&panel,NULL);
  Bitmap* icon=loadImg(L"caisse-icon.png"); if(icon) g.DrawImage(icon,RectF(r.X+r.Width/2-70,r.Y+24,140,140));
  float y=r.Y+180;
  drawTextC(g,L"Caisse Shawarma +213",gF(26,true),RectF(r.X,y,r.Width,36),Color(255,16,42,38),true); y+=44;
  drawTextC(g,L"Informations — Édition Windows 7 SP1 32-bit V1.1.0 — SQLite",gF(15,false,true),RectF(r.X,y,r.Width,26),Color(255,242,109,0),true); y+=48;
  drawTextC(g,L"Créateur de l'application",gF(13),RectF(r.X,y,r.Width,22),Color(255,90,120,112),true); y+=26;
  drawTextC(g,L"Ouadah Bensalah Nassim",gF(22,true),RectF(r.X,y,r.Width,32),Color(255,16,42,38),true); y+=44;
  drawTextC(g,L"Téléphone : +213779111021",gF(16),RectF(r.X,y,r.Width,26),Color(255,16,42,38),true); y+=32;
  drawTextC(g,L"E-mail : Xiion@icloud.com",gF(16),RectF(r.X,y,r.Width,26),Color(255,16,42,38),true); y+=32;
  drawTextC(g,L"Ville : OUED RHIOU",gF(16),RectF(r.X,y,r.Width,26),Color(255,16,42,38),true); y+=44;
  RectF pill(r.X+r.Width/2-70,y,140,34);
  LinearGradientBrush ob(pill,Color(255,255,176,102),Color(255,242,109,0),LinearGradientModeVertical);
  roundRect(g,pill,17,&ob,NULL);
  drawTextC(g,L"MUSE AI",gF(16,true),pill,Color(255,255,255,255),true);
}

// ---------- screens with controls ----------
enum{ ID_SEARCH=1001,ID_RECU,ID_BTN_VALIDER,ID_BTN_ANNULER,ID_BTN_REMISE,ID_BTN_ATTENTE,ID_BTN_ATT_LIST,
  ID_Q500,ID_Q1000,ID_Q2000,ID_LIST,ID_DATE,ID_J_SEARCH,ID_J_DETAIL,ID_J_CANCEL,ID_J_REPRINT,ID_J_DELETE,ID_J_FOND,
  ID_P_NOM,ID_P_PRIX,ID_P_ACTIF,ID_P_NEW,ID_P_SAVE,ID_P_SAVEPRIX,ID_P_M50,ID_P_P50,ID_P_PHOTO,
  ID_S_NOM,ID_S_UNITE,ID_S_QTE,ID_S_SEUIL,ID_S_ADD,ID_S_IN,ID_S_OUT,ID_S_DEL,
  ID_R_JOUR,ID_R_SEM,ID_R_MOIS,ID_R_TEXT,
  ID_G_PIN,ID_G_PRINT,ID_G_PRINTER,ID_G_WIDTH,ID_G_DRAWER,ID_G_COM,ID_G_TESTPRINT,ID_G_TESTDRAWER,
  ID_G_BACKUP,ID_G_RESTORE,ID_G_BACKDIR,ID_G_USER,ID_G_PINEDIT,ID_G_SETPIN,ID_G_FOND,ID_G_SAVEFOND,ID_G_SAVE,ID_G_AUTOSTART,ID_SCROLL_UP,ID_SCROLL_DOWN,ID_RECU_PAD,ID_PRIX_PAD,ID_P_COMPO,
  ID_A_DATE,ID_A_ARTICLE,ID_A_CAT,ID_A_QTE,ID_A_UNITE,ID_A_PRIX,ID_A_TOTAL,ID_A_FOURN,ID_A_NOTE,
  ID_A_ING,ID_A_ADD,ID_A_EDIT,ID_A_DEL,ID_A_NEW,ID_A_PAD,ID_H_JOUR,ID_H_SEM,ID_H_MOIS,ID_H_SEARCH,ID_H_GO,ID_BTN_TABLE,ID_BTN_EMPORTER,ID_BTN_CUISINE,ID_BTN_REPRINT_LAST,ID_J_CLOTURE,ID_J_RESET,ID_TABLE0=1300,ID_P_CAT0=1200,ID_ST_TAB0=1210,ID_A_MODE0=1220 };
static HWND g_list=NULL; static std::vector<int> g_listIds;
static int g_editProdId=0; static ws g_editPhoto; static int g_stockTab=0; static int g_editAchatId=0; static int g_histDays=30;
static HWND mkList(int x,int y,int w,int h){
  HWND c=mkCtrl(WC_LISTVIEWW,L"",x,y,w,h,LVS_REPORT|LVS_SINGLESEL|WS_BORDER|WS_TABSTOP,ID_LIST);
  ListView_SetExtendedListViewStyle(c,LVS_EX_FULLROWSELECT|LVS_EX_GRIDLINES);
  HIMAGELIST il=ImageList_Create(1,38,ILC_COLOR,1,1); ListView_SetImageList(c,il,LVSIL_SMALL);
  SendMessageW(c,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  g_list=c; return c;
}
static void listCol(HWND c,int i,const wchar_t* t,int w){ LVCOLUMNW col; memset(&col,0,sizeof col); col.mask=LVCF_TEXT|LVCF_WIDTH; col.pszText=(LPWSTR)t; col.cx=w; ListView_InsertColumn(c,i,&col); }
static void listRow(HWND c,const std::vector<ws>& cells){
  LVITEMW it; memset(&it,0,sizeof it); it.mask=LVIF_TEXT; it.iItem=ListView_GetItemCount(c);
  it.pszText=(LPWSTR)cells[0].c_str(); int idx=ListView_InsertItem(c,&it);
  for(size_t i=1;i<cells.size();i++) ListView_SetItemText(c,idx,(int)i,(LPWSTR)cells[i].c_str());
}
static int listSel(){ return g_list?ListView_GetNextItem(g_list,-1,LVNI_SELECTED):-1; }
static void panelTitle(Graphics& g,int W,const ws& t){
  RectF r(140,58,(float)W-148,44); SolidBrush sb(Color(200,240,248,245)); roundRect(g,r,14,&sb,NULL);
  drawTextC(g,t,gF(18,true),RectF(156,58,(float)W-180,44),Color(255,16,42,38));
}
static void buildVenteControls(int W,int H){
  int ticketW=W<1100?272:300; int tx=W-ticketW-8;
  g_search=mkEdit(L"",140,H-40,238,30,ID_SEARCH); mkKbBtn(ID_SEARCH,382,H-40,54,30);
  SendMessageW(g_search,EM_SETCUEBANNER,TRUE,(LPARAM)L"Rechercher un produit… (Ctrl+F)");
  int by=H-222;
  mkLabel(L"Reçu (DA) :",tx+12,by+4,80,22);
  g_recu=mkEdit(L"",tx+96,by,ticketW-162,34,ID_RECU,ES_NUMBER);
  HWND pad=mkBtn(L"123",tx+ticketW-60,by,48,34,ID_RECU_PAD); SendMessageW(pad,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  by+=42;
  mkBtn(L"+500",tx+12,by,(ticketW-36)/3,36,ID_Q500);
  mkBtn(L"+1000",tx+18+(ticketW-36)/3,by,(ticketW-36)/3,36,ID_Q1000);
  mkBtn(L"+2000",tx+24+2*(ticketW-36)/3,by,(ticketW-36)/3,36,ID_Q2000);
  by+=44;
  mkBtn(L"Remise",tx+12,by,(ticketW-30)/2,38,ID_BTN_REMISE);
  mkBtn(L"En attente",tx+18+(ticketW-30)/2,by,(ticketW-30)/2,38,ID_BTN_ATTENTE);
  mkBtn(L"Tickets en attente",458,H-40,150,30,ID_BTN_ATT_LIST);
  mkBtn(g_aTable?L"● À table":L"À table",tx+12,62,(ticketW-30)/2,32,ID_BTN_TABLE);
  mkBtn(!g_aTable?L"● À emporter":L"À emporter",tx+18+(ticketW-30)/2,62,(ticketW-30)/2,32,ID_BTN_EMPORTER);
  mkBtn(L"Envoyer en cuisine",tx+12,H-96,(ticketW-30)/2,38,ID_BTN_CUISINE);
  mkBtn(L"Réimprimer dernier",tx+18+(ticketW-30)/2,H-96,(ticketW-30)/2,38,ID_BTN_REPRINT_LAST);
  if(g_aTable){ int gw=W-132-ticketW-18; int tw=(gw-30)/4;
    for(int i=0;i<8;i++){ int x=138+(i%4)*(tw+6), y=H-126+(i/4)*42;
      HWND b=mkBtn(fmt(L"Table %d%s",i+1,g_db.tableOcc[i]?L" OCCUPÉE":L""),x,y,tw,38,ID_TABLE0+i);
      if(g_table==i+1) SendMessageW(b,WM_SETFONT,(WPARAM)g_fontBig,TRUE); } }
  // valider / annuler bottom of ticket
  HWND v=mkBtn(L"VALIDER",tx+12,H-52,ticketW-118,42,ID_BTN_VALIDER);
  SendMessageW(v,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  mkBtn(L"Annuler",tx+ticketW-98,H-52,86,42,ID_BTN_ANNULER);
  syncRecuEnabled();
}
// Reçu + pavé + espèces rapides actifs seulement avec un produit au ticket :
// ticket vide => Reçu effacé et verrouillé, Monnaie reste 0 DA.
static void syncRecuEnabled(){
  if(!g_hwnd||!g_recu) return;
  bool on=!g_ticket.empty();
  if(!on) SetWindowTextW(g_recu,L"");
  EnableWindow(g_recu,on);
  int ids[]={ID_RECU_PAD,ID_Q500,ID_Q1000,ID_Q2000};
  for(int id:ids){ HWND c=GetDlgItem(g_hwnd,id); if(c) EnableWindow(c,on); }
}
static ws isoFromFr(const ws& fr){ // JJ/MM/AAAA -> iso
  if(fr.size()>=10) return fr.substr(6,4)+L"-"+fr.substr(3,2)+L"-"+fr.substr(0,2); return todayStr();
}
static void fillJournal(){
  if(!g_list) return; ListView_DeleteAllItems(g_list); g_listIds.clear();
  HWND d=GetDlgItem(g_hwnd,ID_DATE); ws day=d?isoFromFr(trim(ctrlText(d))):todayStr();
  long ca=0; int tickets=0;
  for(int i=(int)g_db.ventes.size()-1;i>=0;i--){ Vente& v=g_db.ventes[i];
    if(v.dateHeure.substr(0,10)!=day) continue;
    int items=0; for(auto&l:v.lignes) items+=l.qte;
    listRow(g_list,{fmt(L"%d",v.id),v.dateHeure.substr(11,5),v.vendeur,fmt(L"%d",items),
      v.remise?fmt(L"-%d",v.remise):L"-",money(v.total),v.annulee?L"ANNULÉE":L"OK"});
    g_listIds.push_back(v.id); if(!v.annulee){ ca+=v.total; tickets++; }
  }
  HWND t=GetDlgItem(g_hwnd,ID_R_TEXT);
  if(t) SetWindowTextW(t,fmt(L"Jour %s — Tickets : %d   CA net : %s",dateFr(day).c_str(),tickets,money((int)ca).c_str()).c_str());
}
static void buildJournal(int W,int H){
  mkLabel(L"Date (JJ/MM/AAAA) :",146,116,140,24);
  mkEdit(dateFr(todayStr()),290,112,104,28,ID_DATE); mkKbBtn(ID_DATE,398,112,44,28);
  mkBtn(L"Afficher",448,112,100,28,ID_J_SEARCH);
  HWND t=mkLabel(L"",556,116,W-576,24); SetWindowLongPtrW(t,GWLP_ID,ID_R_TEXT);
  HWND c=mkList(140,150,W-212,H-230);
  listCol(c,0,L"N°",50); listCol(c,1,L"Heure",70); listCol(c,2,L"Vendeur",130); listCol(c,3,L"Articles",80);
  listCol(c,4,L"Remise",90); listCol(c,5,L"Total",110); listCol(c,6,L"État",110);
  int by=H-66;
  mkBtn(L"Détail",140,by,90,36,ID_J_DETAIL); mkBtn(L"Réimprimer",238,by,110,36,ID_J_REPRINT);
  mkBtn(L"Annuler",356,by,90,36,ID_J_CANCEL); mkBtn(L"Fond",454,by,80,36,ID_J_FOND);
  mkBtn(g_db.get(L"jour_cloture")==todayStr()?L"Rouvrir la journée":L"Clôture la journée",542,by,170,36,ID_J_CLOTURE);
  mkBtn(L"Remise à zéro (Admin)",720,by,180,36,ID_J_RESET);
  HWND del=mkBtn(L"Supprimer",908,by,110,36,ID_J_DELETE); SendMessageW(del,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  if(!g_isAdmin) EnableWindow(del,FALSE); // seller read-only; PIN off = admin
  fillJournal();
}
static void fillProduits(){
  if(!g_list) return; ListView_DeleteAllItems(g_list); g_listIds.clear();
  std::vector<Produit> s=g_db.produits;
  std::sort(s.begin(),s.end(),[](const Produit&a,const Produit&b){ if(a.categorie!=b.categorie)return a.categorie<b.categorie; return a.ordre<b.ordre; });
  for(auto&p:s){ listRow(g_list,{p.nom,CATEGORIES[p.categorie],money(p.prix),p.actif?L"Actif":L"Masqué"}); g_listIds.push_back(p.id); }
}
static void produitFormFromSelection(){
  int sel=listSel(); if(sel<0||sel>=(int)g_listIds.size()) return;
  Produit* p=g_db.prodById(g_listIds[sel]); if(!p) return; g_editProdId=p->id; g_editPhoto=p->image;
  SetWindowTextW(GetDlgItem(g_hwnd,ID_P_NOM),p->nom.c_str());
  SetWindowTextW(GetDlgItem(g_hwnd,ID_P_PRIX),fmt(L"%d",p->prix).c_str());
  for(int i=0;i<5;i++) CheckDlgButton(g_hwnd,ID_P_CAT0+i,i==p->categorie?BST_CHECKED:BST_UNCHECKED);
  { HWND ce=GetDlgItem(g_hwnd,ID_P_COMPO); if(ce) SetWindowTextW(ce,p->composition.c_str()); }
  CheckDlgButton(g_hwnd,ID_P_ACTIF,p->actif?BST_CHECKED:BST_UNCHECKED);
  HWND ph=GetDlgItem(g_hwnd,ID_R_TEXT); if(ph) SetWindowTextW(ph,(L"Photo : "+(p->image.empty()?ws(L"(aucune)"):p->image)).c_str());
}
static void buildProduits(int W,int H){
  int lw=W-614; if(lw<340)lw=340;
  HWND c=mkList(140,112,lw,H-130);
  listCol(c,0,L"Produit",158); listCol(c,1,L"Catégorie",118); listCol(c,2,L"Prix",62); listCol(c,3,L"État",62);
  int fx=150+lw, fw=W-fx-16, y=110;
  mkLabel(L"Nom du produit / du pack :",fx,y,fw,18); y+=20; mkEdit(L"",fx,y,fw-58,28,ID_P_NOM); mkKbBtn(ID_P_NOM,fx+fw-54,y,54,28); y+=34;
  mkLabel(L"Prix (DA) — pour un pack : un seul prix pour tout :",fx,y,fw,18); y+=20;
  mkEdit(L"",fx,y,fw-204,34,ID_P_PRIX,ES_NUMBER);
  mkBtn(L"−50",fx+fw-196,y,60,34,ID_P_M50); mkBtn(L"+50",fx+fw-132,y,60,34,ID_P_P50);
  HWND pp=mkBtn(L"123",fx+fw-66,y,62,34,ID_PRIX_PAD); SendMessageW(pp,WM_SETFONT,(WPARAM)g_fontB,TRUE); y+=40;
  HWND sp=mkBtn(L"Enregistrer le prix",fx,y,fw,32,ID_P_SAVEPRIX); SendMessageW(sp,WM_SETFONT,(WPARAM)g_fontB,TRUE); y+=40;
  mkLabel(L"Catégorie — choisissez la page de vente :",fx,y,fw,18); y+=22;
  for(int i=0;i<5;i++){ ws catLbl=CATEGORIES[i]; { size_t q=0; while((q=catLbl.find(L'&',q))!=ws::npos){ catLbl.insert(q,L"&"); q+=2; } }
    int col=i%2,row=i/2; int bw=(i==4)?fw:fw/2-4;
    mkCtrl(L"BUTTON",catLbl,fx+col*(fw/2),y+row*32,bw,30,
      BS_AUTORADIOBUTTON|BS_PUSHLIKE|WS_TABSTOP|(i==0?WS_GROUP:0),ID_P_CAT0+i); }
  CheckDlgButton(g_hwnd,ID_P_CAT0,BST_CHECKED); y+=102;
  mkLabel(L"Composition / description (pack : ex. 2× Sandwich shawarma + 1 Plat Arabia + 2 Boissons + Sauce toumia) :",fx,y,fw,30); y+=32;
  mkCtrl(L"EDIT",L"",fx,y,fw-58,42,WS_BORDER|ES_MULTILINE|ES_AUTOVSCROLL|WS_TABSTOP,ID_P_COMPO); mkKbBtn(ID_P_COMPO,fx+fw-54,y,54,42); y+=48;
  mkCtrl(L"BUTTON",L"Produit actif (visible en vente)",fx,y,fw/2,26,BS_AUTOCHECKBOX|WS_TABSTOP,ID_P_ACTIF);
  CheckDlgButton(g_hwnd,ID_P_ACTIF,BST_CHECKED);
  mkBtn(L"Choisir photo…",fx+fw/2,y-2,fw/2-4,32,ID_P_PHOTO); y+=36;
  HWND ph=mkLabel(L"Photo : (aucune — icône cadeau pour un pack)",fx,y,fw,20); SetWindowLongPtrW(ph,GWLP_ID,ID_R_TEXT); y+=26;
  mkBtn(L"Nouveau produit",fx,y,(fw-8)/2,36,ID_P_NEW);
  HWND sv=mkBtn(L"Enregistrer",fx+(fw+8)/2,y,(fw-8)/2,36,ID_P_SAVE); SendMessageW(sv,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  fillProduits();
  if(!g_isAdmin){ // seller read-only
    int ids[]={ID_P_NOM,ID_P_PRIX,ID_P_M50,ID_P_P50,ID_P_SAVEPRIX,ID_P_ACTIF,ID_P_PHOTO,ID_P_NEW,ID_P_SAVE,ID_P_COMPO,ID_KB_OPEN+ID_P_NOM,ID_KB_OPEN+ID_P_COMPO};
    for(int id:ids) EnableWindow(GetDlgItem(g_hwnd,id),FALSE);
    for(int i=0;i<5;i++) EnableWindow(GetDlgItem(g_hwnd,ID_P_CAT0+i),FALSE);
  }
}
static std::vector<int> g_ingComboIds;
static ws bilanText(const ws& from,const ws& to){
  long ca=ventesCaPeriode(g_db,from,to), ach=achatsTotalPeriode(g_db,from,to);
  return fmt(L"Ventes : %s    Achats : %s    Ventes - Achats : %s%s  (pas un bénéfice net)",
    money((int)ca).c_str(),money((int)ach).c_str(),money((int)(ca-ach)).c_str(),(ca-ach)<0?L"  PERTE":L"");
}
static void fillStock(){
  if(!g_list) return; ListView_DeleteAllItems(g_list); g_listIds.clear();
  for(auto&g:g_db.stock){ bool bas=g.qte<=g.seuil;
    listRow(g_list,{g.nom,fmt(L"%.2f %s",g.qte,g.unite.c_str()),fmt(L"%.2f",g.seuil),
      g.coutMoyen>0?fmt(L"%.0f DA",g.coutMoyen):L"-",bas?L"⚠ STOCK BAS":L"OK"});
    g_listIds.push_back(g.id); }
}
static void fillAchatsList(const ws& from,const ws& to,const ws& search){
  if(!g_list) return; ListView_DeleteAllItems(g_list); g_listIds.clear();
  for(int i=(int)g_db.achats.size()-1;i>=0;i--){ Achat& a=g_db.achats[i];
    if(a.date<from||a.date>to) continue;
    if(!search.empty()&&!containsCI(a.article,search)&&!containsCI(a.fournisseur,search)) continue;
    listRow(g_list,{dateFr(a.date),a.article,fmt(L"%.2f %s",a.qte,a.unite.c_str()),
      fmt(L"%.0f DA",a.prixUnitaire),money(a.total),a.ingredientId?L"Au stock":L"Dépense"});
    g_listIds.push_back(a.id); }
}
static void achatTotalLabel(){
  HWND t=GetDlgItem(g_hwnd,ID_A_TOTAL); if(!t) return;
  double q=toDbl(ctrlText(GetDlgItem(g_hwnd,ID_A_QTE)));
  double pu=toDbl(ctrlText(GetDlgItem(g_hwnd,ID_A_PRIX)));
  SetWindowTextW(t,(L"Total : "+money(achatTotalCalc(q,pu))).c_str());
}
static Achat achatFormRead(){
  Achat a;
  a.date=isoFromFr(trim(ctrlText(GetDlgItem(g_hwnd,ID_A_DATE))));
  a.article=trim(ctrlText(GetDlgItem(g_hwnd,ID_A_ARTICLE)));
  wchar_t buf[256]={0}; GetWindowTextW(GetDlgItem(g_hwnd,ID_A_CAT),buf,255); a.categorie=buf;
  if(a.categorie.empty()) a.categorie=L"Autre";
  a.qte=toDbl(ctrlText(GetDlgItem(g_hwnd,ID_A_QTE)));
  a.unite=trim(ctrlText(GetDlgItem(g_hwnd,ID_A_UNITE))); if(a.unite.empty())a.unite=L"pièce";
  a.prixUnitaire=toDbl(ctrlText(GetDlgItem(g_hwnd,ID_A_PRIX)));
  a.fournisseur=trim(ctrlText(GetDlgItem(g_hwnd,ID_A_FOURN)));
  a.note=trim(ctrlText(GetDlgItem(g_hwnd,ID_A_NOTE)));
  bool auStock=IsDlgButtonChecked(g_hwnd,ID_A_MODE0+1)==BST_CHECKED;
  if(auStock){ HWND ic=GetDlgItem(g_hwnd,ID_A_ING); int sel=SendMessageW(ic,CB_GETCURSEL,0,0);
    if(sel>=0&&sel<(int)g_ingComboIds.size()) a.ingredientId=g_ingComboIds[sel]; }
  return a;
}
static void achatFormFill(const Achat& a){
  g_editAchatId=a.id;
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_DATE),dateFr(a.date).c_str());
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_ARTICLE),a.article.c_str());
  HWND cc=GetDlgItem(g_hwnd,ID_A_CAT);
  for(int i=0;i<4;i++) if(a.categorie==ACHAT_CATS[i]) SendMessageW(cc,CB_SETCURSEL,i,0);
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_QTE),fmt(L"%.2f",a.qte).c_str());
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_UNITE),a.unite.c_str());
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_PRIX),fmt(L"%.0f",a.prixUnitaire).c_str());
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_FOURN),a.fournisseur.c_str());
  SetWindowTextW(GetDlgItem(g_hwnd,ID_A_NOTE),a.note.c_str());
  CheckDlgButton(g_hwnd,ID_A_MODE0,a.ingredientId?BST_UNCHECKED:BST_CHECKED);
  CheckDlgButton(g_hwnd,ID_A_MODE0+1,a.ingredientId?BST_CHECKED:BST_UNCHECKED);
  if(a.ingredientId){ HWND ic=GetDlgItem(g_hwnd,ID_A_ING);
    for(size_t i=0;i<g_ingComboIds.size();i++) if(g_ingComboIds[i]==a.ingredientId) SendMessageW(ic,CB_SETCURSEL,(WPARAM)i,0); }
  achatTotalLabel();
}
static void buildStockTabs(int W){
  const wchar_t* tabs[3]={L"Stock",L"Achats du jour",L"Historique des achats"};
  int x=140; int widths[3]={130,190,230};
  for(int i=0;i<3;i++){ HWND b=mkBtn(tabs[i],x,112,widths[i],40,ID_ST_TAB0+i);
    if(i==g_stockTab) SendMessageW(b,WM_SETFONT,(WPARAM)g_fontB,TRUE);
    x+=widths[i]+8; }
  (void)W;
}
static void buildStock(int W,int H){
  buildStockTabs(W);
  int lw=W-614; if(lw<340)lw=340;
  if(g_stockTab==0){
    HWND c=mkList(140,164,lw,H-244);
    listCol(c,0,L"Ingrédient",150); listCol(c,1,L"Quantité",110); listCol(c,2,L"Seuil",70);
    listCol(c,3,L"Coût moyen",95); listCol(c,4,L"État",105);
    int fx=W-400,fw=384,y=164;
    mkLabel(L"Nom :",fx,y,fw,20); y+=22; mkEdit(L"",fx,y,fw-58,28,ID_S_NOM); mkKbBtn(ID_S_NOM,fx+fw-54,y,54,28); y+=36;
    mkLabel(L"Unité (kg, L, pièce…) :",fx,y,180,20); mkLabel(L"Seuil d'alerte :",fx+200,y,180,20); y+=22;
    mkEdit(L"kg",fx,y,126,28,ID_S_UNITE); mkKbBtn(ID_S_UNITE,fx+130,y,50,28); mkEdit(L"0",fx+200,y,180,28,ID_S_SEUIL); y+=40;
    mkBtn(L"Ajouter l'ingrédient",fx,y,fw,34,ID_S_ADD); y+=48;
    mkLabel(L"Quantité entrée / sortie :",fx,y,fw,20); y+=22; mkEdit(L"1",fx,y,fw,30,ID_S_QTE); y+=40;
    mkBtn(L"Entrée (+)",fx,y,(fw-8)/2,36,ID_S_IN); mkBtn(L"Sortie (−)",fx+(fw+8)/2,y,(fw-8)/2,36,ID_S_OUT); y+=46;
    mkBtn(L"Supprimer l'ingrédient",fx,y,fw,32,ID_S_DEL); y+=48;
    mkLabel(L"Les achats « au stock » augmentent la quantité et\nle coût moyen automatiquement.",fx,y,fw,44);
    fillStock();
    if(!g_isAdmin){ int ids[]={ID_S_NOM,ID_S_UNITE,ID_S_SEUIL,ID_S_ADD,ID_S_QTE,ID_S_IN,ID_S_OUT,ID_S_DEL,ID_KB_OPEN+ID_S_NOM,ID_KB_OPEN+ID_S_UNITE};
      for(int id:ids) EnableWindow(GetDlgItem(g_hwnd,id),FALSE); }
    return;
  }
  if(g_stockTab==2){
    mkBtn(L"Aujourd'hui",140,164,140,36,ID_H_JOUR); mkBtn(L"7 jours",288,164,110,36,ID_H_SEM);
    mkBtn(L"30 jours",406,164,110,36,ID_H_MOIS);
    mkEdit(L"",530,164,164,36,ID_H_SEARCH); mkKbBtn(ID_H_SEARCH,698,164,54,36);
    SendMessageW(GetDlgItem(g_hwnd,ID_H_SEARCH),EM_SETCUEBANNER,TRUE,(LPARAM)L"Rechercher article / fournisseur…");
    mkBtn(L"Afficher",758,164,110,36,ID_H_GO);
    HWND t=mkLabel(L"",140,208,W-156,26); SetWindowLongPtrW(t,GWLP_ID,ID_R_TEXT);
    SendMessageW(t,WM_SETFONT,(WPARAM)g_fontB,TRUE);
    HWND c=mkList(140,240,W-212,H-320);
    listCol(c,0,L"Date",95); listCol(c,1,L"Article",230); listCol(c,2,L"Quantité",120);
    listCol(c,3,L"Prix unit.",100); listCol(c,4,L"Total",110); listCol(c,5,L"Type",110);
    time_t now=time(NULL); struct tm* lt=localtime(&now); lt->tm_hour=0;lt->tm_min=0;lt->tm_sec=0;
    time_t start=mktime(lt)-(g_histDays-1)*86400; struct tm* st=localtime(&start);
    ws from=fmt(L"%04d-%02d-%02d",st->tm_year+1900,st->tm_mon+1,st->tm_mday);
    fillAchatsList(from,todayStr(),L"");
    SetWindowTextW(t,bilanText(from,todayStr()).c_str());
    return;
  }
  // Achats du jour
  HWND bt=mkLabel(bilanText(todayStr(),todayStr()),140,160,W-156,26);
  SendMessageW(bt,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  HWND c=mkList(140,192,lw,H-272);
  SendMessageW(c,WM_SETFONT,(WPARAM)g_fontSmall,TRUE);
  listCol(c,0,L"Date",72); listCol(c,1,L"Article",96); listCol(c,2,L"Qté",64);
  listCol(c,3,L"Prix u.",60); listCol(c,4,L"Total",68); listCol(c,5,L"Type",50);
  int fx=W-400,fw=384,y=192;
  mkLabel(L"Date :",fx,y+4,52,20); mkEdit(dateFr(todayStr()),fx+54,y,96,28,ID_A_DATE); mkKbBtn(ID_A_DATE,fx+154,y,44,28);
  HWND tl=mkLabel(L"Total : 0 DA",fx+204,y+2,fw-204,26); SetWindowLongPtrW(tl,GWLP_ID,ID_A_TOTAL);
  SendMessageW(tl,WM_SETFONT,(WPARAM)g_fontB,TRUE); y+=36;
  mkLabel(L"Article acheté (texte libre) :",fx,y,fw,18); y+=20; mkEdit(L"",fx,y,fw-58,30,ID_A_ARTICLE); mkKbBtn(ID_A_ARTICLE,fx+fw-54,y,54,30); y+=38;
  mkLabel(L"Catégorie :",fx,y,190,18); mkLabel(L"Unité :",fx+200,y,180,18); y+=20;
  HWND cc=mkCtrl(L"COMBOBOX",L"",fx,y,190,160,CBS_DROPDOWNLIST|WS_TABSTOP,ID_A_CAT);
  for(int i=0;i<4;i++) SendMessageW(cc,CB_ADDSTRING,0,(LPARAM)ACHAT_CATS[i]);
  SendMessageW(cc,CB_SETCURSEL,0,0);
  mkEdit(L"kg",fx+200,y,126,28,ID_A_UNITE); mkKbBtn(ID_A_UNITE,fx+330,y,54,28); y+=38;
  mkLabel(L"Quantité :",fx,y,150,18); mkLabel(L"Prix unitaire (DA) :",fx+160,y,220,18); y+=20;
  mkEdit(L"1",fx,y,150,32,ID_A_QTE);
  mkEdit(L"",fx+160,y,150,32,ID_A_PRIX);
  mkBtn(L"123",fx+318,y,62,32,ID_A_PAD); y+=42;
  mkLabel(L"Fournisseur (optionnel) :",fx,y,190,18); mkLabel(L"Note (optionnel) :",fx+200,y,180,18); y+=20;
  mkEdit(L"",fx,y,134,28,ID_A_FOURN); mkKbBtn(ID_A_FOURN,fx+138,y,52,28); mkEdit(L"",fx+200,y,128,28,ID_A_NOTE); mkKbBtn(ID_A_NOTE,fx+332,y,52,28); y+=38;
  mkCtrl(L"BUTTON",L"Dépense seulement",fx,y,190,30,BS_AUTORADIOBUTTON|BS_PUSHLIKE|WS_TABSTOP|WS_GROUP,ID_A_MODE0);
  mkCtrl(L"BUTTON",L"Ajouter au stock",fx+198,y,182,30,BS_AUTORADIOBUTTON|BS_PUSHLIKE|WS_TABSTOP,ID_A_MODE0+1);
  CheckDlgButton(g_hwnd,ID_A_MODE0,BST_CHECKED); y+=38;
  HWND ic=mkCtrl(L"COMBOBOX",L"",fx,y,fw,200,CBS_DROPDOWNLIST|WS_TABSTOP,ID_A_ING);
  g_ingComboIds.clear();
  for(auto&g:g_db.stock){ SendMessageW(ic,CB_ADDSTRING,0,(LPARAM)(g.nom+L" ("+g.unite+L")").c_str()); g_ingComboIds.push_back(g.id); }
  if(!g_ingComboIds.empty()) SendMessageW(ic,CB_SETCURSEL,0,0);
  y+=40;
  HWND ab=mkBtn(L"Ajouter l'achat",fx,y,fw,40,ID_A_ADD); SendMessageW(ab,WM_SETFONT,(WPARAM)g_fontB,TRUE); y+=48;
  mkBtn(L"Modifier (sélection)",fx,y,(fw-8)/2,36,ID_A_EDIT);
  mkBtn(L"Supprimer (sélection)",fx+(fw+8)/2,y,(fw-8)/2,36,ID_A_DEL); y+=44;
  mkBtn(L"Nouvel achat (vider)",fx,y,fw,32,ID_A_NEW);
  fillAchatsList(todayStr(),todayStr(),L"");
  if(g_listIds.empty()){
    // empty state is shown in the bilan line area via list being empty; add hint label under list
    mkLabel(L"Aucun achat aujourd'hui — ajoutez votre premier achat.",140,H-72,lw,24);
  }
  achatTotalLabel();
  if(!g_isAdmin){ int ids[]={ID_A_DATE,ID_A_ARTICLE,ID_A_CAT,ID_A_QTE,ID_A_UNITE,ID_A_PRIX,ID_A_FOURN,ID_A_NOTE,
      ID_A_MODE0,ID_A_MODE0+1,ID_A_ING,ID_A_ADD,ID_A_EDIT,ID_A_DEL,ID_A_NEW,ID_A_PAD,
      ID_KB_OPEN+ID_A_DATE,ID_KB_OPEN+ID_A_ARTICLE,ID_KB_OPEN+ID_A_UNITE,ID_KB_OPEN+ID_A_FOURN,ID_KB_OPEN+ID_A_NOTE};
    for(int id:ids) EnableWindow(GetDlgItem(g_hwnd,id),FALSE); }
}
static ws rapportText(int days){
  time_t now=time(NULL); struct tm* lt=localtime(&now);
  lt->tm_hour=0;lt->tm_min=0;lt->tm_sec=0; time_t start=mktime(lt)-(days-1)*86400;
  struct tm* st=localtime(&start); ws from=fmt(L"%04d-%02d-%02d",st->tm_year+1900,st->tm_mon+1,st->tm_mday);
  long ca=0; int tickets=0,annul=0; long remises=0;
  std::map<ws,std::pair<int,long> > top; long parCat[5]={0,0,0,0,0};
  for(auto&v:g_db.ventes){ if(v.dateHeure.substr(0,10)<from) continue;
    if(v.annulee){ annul++; continue; } ca+=v.total; tickets++; remises+=v.remise;
    for(auto&l:v.lignes){ top[l.nom].first+=l.qte; top[l.nom].second+=(long)l.prix*l.qte;
      Produit* p=g_db.prodById(l.produitId); if(p&&p->categorie>=0&&p->categorie<5) parCat[p->categorie]+=(long)l.prix*l.qte; } }
  ws o=fmt(L"Période : %s → %s\r\n\r\nChiffre d'affaires net : %s\r\nTickets : %d\r\nTicket moyen : %s\r\nRemises : %s\r\nAnnulations : %d\r\n\r\nPar catégorie :\r\n",
    dateFr(from).c_str(),dateFr(todayStr()).c_str(),money((int)ca).c_str(),tickets,
    money(tickets?(int)(ca/tickets):0).c_str(),money((int)remises).c_str(),annul);
  for(int i=0;i<5;i++) o+=fmt(L"  %s : %s\r\n",CATEGORIES[i],money((int)parCat[i]).c_str());
  { long ach=achatsTotalPeriode(g_db,from,todayStr());
    o+=fmt(L"\r\nAchats (dépenses) : %s\r\nVentes - Achats : %s%s\r\n(pas un bénéfice net : charges non incluses)\r\n",
      money((int)ach).c_str(),money((int)(ca-ach)).c_str(),(ca-ach)<0?L"  (perte)":L""); }
  o+=L"\r\nMeilleures ventes :\r\n";
  std::vector<std::pair<ws,std::pair<int,long> > > v(top.begin(),top.end());
  std::sort(v.begin(),v.end(),[](auto&a,auto&b){ return a.second.first>b.second.first; });
  for(size_t i=0;i<v.size()&&i<10;i++) o+=fmt(L"  %d × %s — %s\r\n",v[i].second.first,v[i].first.c_str(),money((int)v[i].second.second).c_str());
  if(v.empty()) o+=L"  (aucune vente)\r\n";
  return o;
}
static void buildRapports(int W,int H){
  mkBtn(L"Aujourd'hui",140,112,140,34,ID_R_JOUR); mkBtn(L"7 jours",290,112,120,34,ID_R_SEM); mkBtn(L"30 jours",420,112,120,34,ID_R_MOIS);
  HWND t=mkCtrl(L"EDIT",rapportText(1),140,160,W-156,H-180,WS_BORDER|ES_MULTILINE|ES_READONLY|WS_VSCROLL,ID_R_TEXT);
  SendMessageW(t,WM_SETFONT,(WPARAM)g_font,TRUE);
}
static void buildReglages(int W,int H){
  int x=150,y=116; int colW=(W-180)/2;
  mkCtrl(L"BUTTON",L"Activer le code PIN (admin + vendeurs)",x,y,colW,28,BS_AUTOCHECKBOX|WS_TABSTOP,ID_G_PIN);
  CheckDlgButton(g_hwnd,ID_G_PIN,g_db.get(L"pin_actif",L"0")==L"1"?BST_CHECKED:BST_UNCHECKED); y+=36;
  mkLabel(L"Utilisateur :",x,y,110,22);
  HWND uc=mkCtrl(L"COMBOBOX",L"",x+110,y-2,170,200,CBS_DROPDOWNLIST|WS_TABSTOP,ID_G_USER);
  for(auto&u:g_db.users) SendMessageW(uc,CB_ADDSTRING,0,(LPARAM)u.nom.c_str());
  SendMessageW(uc,CB_SETCURSEL,0,0); y+=34;
  mkLabel(L"Nouveau PIN :",x,y,110,22); mkEdit(L"",x+110,y-2,120,28,ID_G_PINEDIT,ES_PASSWORD|ES_NUMBER);
  mkBtn(L"Définir le PIN",x+240,y-2,140,28,ID_G_SETPIN); y+=46;
  mkLabel(L"Fond de caisse (DA) :",x,y,190,22);
  mkEdit(g_db.get(L"fond_caisse",L"0"),x+196,y-2,100,28,ID_G_FOND,ES_NUMBER);
  mkBtn(L"Enregistrer",x+304,y-2,112,28,ID_G_SAVEFOND); y+=52;
  mkCtrl(L"BUTTON",L"Impression ticket activée (80mm ESC/POS)",x,y,colW,28,BS_AUTOCHECKBOX|WS_TABSTOP,ID_G_PRINT);
  CheckDlgButton(g_hwnd,ID_G_PRINT,g_db.get(L"impression_active",L"0")==L"1"?BST_CHECKED:BST_UNCHECKED); y+=36;
  mkLabel(L"Imprimante ticket :",x,y,150,22);
  HWND pc=mkCtrl(L"COMBOBOX",L"",x+150,y-2,colW-160,240,CBS_DROPDOWNLIST|WS_TABSTOP,ID_G_PRINTER);
  std::vector<ws> prs=enumPrinters(); int sel=-1;
  for(size_t i=0;i<prs.size();i++){ SendMessageW(pc,CB_ADDSTRING,0,(LPARAM)prs[i].c_str()); if(prs[i]==g_db.get(L"imprimante")) sel=i; }
  if(sel>=0) SendMessageW(pc,CB_SETCURSEL,sel,0); y+=36;
  mkLabel(L"Largeur rouleau :",x,y,150,22);
  HWND wc=mkCtrl(L"COMBOBOX",L"",x+150,y-2,110,120,CBS_DROPDOWNLIST|WS_TABSTOP,ID_G_WIDTH);
  SendMessageW(wc,CB_ADDSTRING,0,(LPARAM)L"80 mm"); SendMessageW(wc,CB_ADDSTRING,0,(LPARAM)L"58 mm");
  SendMessageW(wc,CB_SETCURSEL,g_db.get(L"largeur_rouleau",L"58")==L"58"?1:0,0); y+=44;
  mkBtn(L"Imprimer un ticket test",x,y,220,34,ID_G_TESTPRINT); y+=52;
  // right column: drawer + backup
  int x2=150+colW+20; int y2=116;
  mkLabel(L"Tiroir-caisse :",x2,y2,colW,22); y2+=26;
  HWND dc=mkCtrl(L"COMBOBOX",L"",x2,y2,colW-10,160,CBS_DROPDOWNLIST|WS_TABSTOP,ID_G_DRAWER);
  const wchar_t* modes[]={L"Désactivé",L"Via imprimante ticket (port RJ11/DK)",L"Déclencheur USB/série (port COM)",L"Manuel (clé)"};
  const wchar_t* vals[]={L"off",L"printer",L"com",L"manual"};
  for(int i=0;i<4;i++){ SendMessageW(dc,CB_ADDSTRING,0,(LPARAM)modes[i]); if(g_db.get(L"tiroir_mode",L"off")==vals[i]) SendMessageW(dc,CB_SETCURSEL,i,0); }
  y2+=38; mkLabel(L"Port COM :",x2,y2,90,22);
  mkEdit(g_db.get(L"tiroir_com",L"COM1"),x2+96,y2-2,84,28,ID_G_COM); mkKbBtn(ID_G_COM,x2+184,y2-2,48,28); y2+=40;
  mkBtn(L"Tester l'ouverture du tiroir",x2,y2,250,34,ID_G_TESTDRAWER); y2+=52;
  mkBtn(L"Sauvegarde maintenant",x2,y2,220,34,ID_G_BACKUP); y2+=44;
  mkBtn(L"Restaurer une sauvegarde…",x2,y2,250,34,ID_G_RESTORE); y2+=44;
  mkBtn(L"Dossier copie USB (optionnel)…",x2,y2,270,34,ID_G_BACKDIR); y2+=48;
  { ws last=g_db.get(L"derniere_sauvegarde_dt");
    ws dir=localBackupDir(); // wrap long XP path at backslashes so it stays visible
    for(size_t i=44;i<dir.size();i+=44){ size_t b=dir.rfind(L'\\',i); if(b!=ws::npos&&b>10) dir.insert(b+1,L"\n"); }
    mkLabel(L"Dernière sauvegarde : "+(last.empty()?ws(L"(à la première fermeture)"):last)+
      L"\nDossier local : "+dir+
      (g_db.get(L"dossier_sauvegarde").empty()?ws(L""):L"\nCopie USB : "+g_db.get(L"dossier_sauvegarde")),x2,y2,colW,92); }
  mkCtrl(L"BUTTON",L"Démarrer avec Windows (ouverture automatique de la caisse)",x,H-104,colW+120,34,BS_AUTOCHECKBOX|WS_TABSTOP,ID_G_AUTOSTART);
  CheckDlgButton(g_hwnd,ID_G_AUTOSTART,autostartEnabled()?BST_CHECKED:BST_UNCHECKED);
  HWND sv=mkBtn(L"Enregistrer les réglages",x,H-58,280,40,ID_G_SAVE); SendMessageW(sv,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  if(!g_isAdmin){ for(HWND c:g_controls) EnableWindow(c,FALSE); }
}
static void buildScreen(){
  closeKb(false);
  clearControls(); g_list=NULL; g_listIds.clear();
  RECT rc; GetClientRect(g_hwnd,&rc); int W=rc.right,H=rc.bottom;
  if(g_screen==SCR_VENTE) buildVenteControls(W,H);
  else if(g_screen==SCR_JOURNAL) buildJournal(W,H);
  else if(g_screen==SCR_PRODUITS) buildProduits(W,H);
  else if(g_screen==SCR_STOCK) buildStock(W,H);
  else if(g_screen==SCR_RAPPORTS) buildRapports(W,H);
  else if(g_screen==SCR_REGLAGES) buildReglages(W,H);
  if(g_screen==SCR_JOURNAL||g_screen==SCR_PRODUITS||g_screen==SCR_STOCK){
    if(g_screen==SCR_JOURNAL){ mkBtn(L"^",W-62,150,44,64,ID_SCROLL_UP); mkBtn(L"v",W-62,222,44,64,ID_SCROLL_DOWN); }
    else { int sx=140+(W-614)-52; mkBtn(L"^",sx,H-220,44,64,ID_SCROLL_UP); mkBtn(L"v",sx,H-148,44,64,ID_SCROLL_DOWN); } }
  InvalidateRect(g_hwnd,NULL,FALSE);
}
static void goScreen(Screen s){ g_screen=s; buildScreen(); }

// ---------- simple modal dialogs ----------
struct DlgState{ ws result; bool done=false,ok=false; HWND edit=NULL,list=NULL,display=NULL; std::vector<int> ids; bool kbShift=false; std::vector<KbKey> kbKeys; std::vector<HWND> kbBtns; };
static LRESULT CALLBACK DlgProc(HWND h,UINT m,WPARAM w,LPARAM l){
  DlgState* st=(DlgState*)GetWindowLongPtrW(h,GWLP_USERDATA);
  if(m==WM_COMMAND){ int id=LOWORD(w);
    if(id==IDOK){ if(st){ if(st->display) st->result=ctrlText(st->display); if(st->edit) st->result=ctrlText(st->edit);
      if(st->list){ int s=SendMessageW(st->list,LB_GETCURSEL,0,0); st->result=(s>=0&&s<(int)st->ids.size())?fmt(L"%d",st->ids[s]):L""; }
      st->ok=true; st->done=true; } return 0; }
    if(id==IDCANCEL){ if(st){ st->ok=false; st->done=true; } return 0; }
    if(id>=3000&&id<=3012&&st&&st->display){
      ws cur=ctrlText(st->display);
      if(id<3010) cur+=wchar_t(L'0'+(id-3000));
      else if(id==3010) cur.clear();
      else if(id==3011){ if(!cur.empty()) cur.erase(cur.size()-1); }
      else if(id==3012){ if(cur.empty()||cur[cur.size()-1]!=L'%') cur+=L'%'; }
      SetWindowTextW(st->display,cur.c_str()); return 0; }
    if(id>=6100&&st&&st->edit){ int idx=id-6100;
      if(idx>=0&&idx<(int)st->kbKeys.size()){ KbKey k=st->kbKeys[idx];
        if(k.kind==5){ st->result=ctrlText(st->edit); st->ok=true; st->done=true; }
        else if(k.kind==2){ st->kbShift=!st->kbShift; bool sv=g_kbShift; g_kbShift=st->kbShift;
          for(size_t i=0;i<st->kbKeys.size()&&i<st->kbBtns.size();i++)
            SetWindowTextW(st->kbBtns[i],kbDisplayLabel(st->kbKeys[i]).c_str());
          g_kbShift=sv; SetFocus(st->edit); }
        else if(k.kind==4){ st->result=ctrlText(st->edit); st->ok=true; st->done=true; }
        else if(k.kind==1){ kbBackspace(st->edit); SetFocus(st->edit); }
        else { ws ins=k.insert;
          if(st->kbShift&&ins.size()==1&&iswalpha(ins[0])) ins=ws(1,kbShiftChar(ins[0]));
          kbInsertInto(st->edit,ins); SetFocus(st->edit); } }
      return 0; }
    if(id==2001&&st&&st->list){ int s=SendMessageW(st->list,LB_GETCURSEL,0,0);
      if(s>=0){ st->result=L"del:"+fmt(L"%d",st->ids[s]); st->ok=true; st->done=true; } return 0; }
    if((id==2002||id==2003)&&st){ st->result=fmt(L"%d",id); st->ok=true; st->done=true; return 0; }
  }
  if(m==WM_CLOSE){ if(st){ st->ok=false; st->done=true; } return 0; }
  return DefWindowProcW(h,m,w,l);
}
static HWND makeDlg(const ws& title,int w,int h,DlgState* st){
  static bool reg=false;
  if(!reg){ WNDCLASSW wc; memset(&wc,0,sizeof wc); wc.lpfnWndProc=DlgProc; wc.hInstance=g_hInst;
    wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1); wc.lpszClassName=L"ShawarmaDlg"; wc.hCursor=LoadCursor(NULL,IDC_ARROW);
    RegisterClassW(&wc); reg=true; }
  RECT pr; GetWindowRect(g_hwnd,&pr);
  HWND d=CreateWindowExW(WS_EX_DLGMODALFRAME,L"ShawarmaDlg",title.c_str(),WS_POPUP|WS_CAPTION|WS_SYSMENU,
    pr.left+((pr.right-pr.left)-w)/2,pr.top+((pr.bottom-pr.top)-h)/2,w,h,g_hwnd,NULL,g_hInst,NULL);
  SetWindowLongPtrW(d,GWLP_USERDATA,(LONG_PTR)st);
  EnableWindow(g_hwnd,FALSE); ShowWindow(d,SW_SHOW); return d;
}
static void runDlg(HWND d,DlgState* st){
  MSG m; while(!st->done&&GetMessageW(&m,NULL,0,0)>0){ if(!IsDialogMessageW(d,&m)){ TranslateMessage(&m); DispatchMessageW(&m); } }
  EnableWindow(g_hwnd,TRUE); DestroyWindow(d); SetForegroundWindow(g_hwnd);
}
static HWND dlgCtrl(HWND d,const wchar_t* cls,const ws& t,int x,int y,int w,int h,DWORD style,int id){
  HWND c=CreateWindowExW(0,cls,t.c_str(),WS_CHILD|WS_VISIBLE|style,x,y,w,h,d,(HMENU)(INT_PTR)id,g_hInst,NULL);
  SendMessageW(c,WM_SETFONT,(WPARAM)g_font,TRUE); return c;
}
static bool promptText(const ws& title,const ws& label,const ws& initial,ws& out,bool password=false){
  DlgState st; HWND d=makeDlg(title,780,470,&st);
  dlgCtrl(d,L"STATIC",label,16,12,740,30,SS_LEFT,0);
  st.edit=dlgCtrl(d,L"EDIT",initial,16,46,740,36,WS_BORDER|ES_AUTOHSCROLL|WS_TABSTOP|(password?ES_PASSWORD:0),100);
  SendMessageW(st.edit,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  { std::vector<std::vector<KbKey> > rows=kbRows(); int idx=0;
    for(size_t ri=0;ri<rows.size();ri++){
      int totalW=0; for(auto&k:rows[ri]) totalW+=k.weight;
      int unit=(748-4*((int)rows[ri].size()-1))/totalW; int x=16, y=94+(int)ri*52;
      for(size_t ki=0;ki<rows[ri].size();ki++){ KbKey k=rows[ri][ki];
        if(k.kind==5) k.label=L"OK";
        int kw=unit*k.weight; if(ki+1==rows[ri].size()) kw=756-x;
        HWND b=dlgCtrl(d,L"BUTTON",kbDisplayLabel(k),x,y,kw,48,BS_PUSHBUTTON|WS_TABSTOP,6100+idx);
        SendMessageW(b,WM_SETFONT,(WPARAM)g_fontB,TRUE);
        st.kbKeys.push_back(k); st.kbBtns.push_back(b); idx++; x+=kw+4; } } }
  dlgCtrl(d,L"BUTTON",L"OK",500,362,120,44,BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK);
  dlgCtrl(d,L"BUTTON",L"Annuler",636,362,120,44,BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL);
  SetFocus(st.edit); SendMessageW(st.edit,EM_SETSEL,0,-1); runDlg(d,&st);
  if(st.ok) out=st.result; return st.ok;
}
static void bigMsg(const ws& s,const ws& title){
  DlgState st; HWND d=makeDlg(title,460,260,&st);
  dlgCtrl(d,L"STATIC",s,20,18,420,130,SS_LEFT,0);
  HWND ok=dlgCtrl(d,L"BUTTON",L"OK",150,180,160,52,BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK);
  SendMessageW(ok,WM_SETFONT,(WPARAM)g_fontBig,TRUE); SetFocus(ok); runDlg(d,&st);
}
static bool bigConfirm(const ws& s){
  DlgState st; HWND d=makeDlg(L"Confirmation",480,270,&st);
  dlgCtrl(d,L"STATIC",s,20,18,440,130,SS_LEFT,0);
  HWND oui=dlgCtrl(d,L"BUTTON",L"OUI",40,185,180,54,BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK);
  HWND non=dlgCtrl(d,L"BUTTON",L"NON",260,185,180,54,BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL);
  SendMessageW(oui,WM_SETFONT,(WPARAM)g_fontBig,TRUE); SendMessageW(non,WM_SETFONT,(WPARAM)g_fontBig,TRUE);
  SetFocus(non); runDlg(d,&st); return st.ok;
}
// Dialogue de fermeture : sauvegarde explicite, avertissement ticket en cours.
// Resultat : 2002 = sauvegarder et fermer, 2003 = mettre en attente puis
// sauvegarder et fermer, IDCANCEL = annuler.
static HWND makeCloseDlg(DlgState* st){
  int items=0; for(auto&l:g_ticket) items+=l.qte;
  int h=items>0?430:370;
  HWND d=makeDlg(L"Fermer la caisse ?",560,h,st);
  dlgCtrl(d,L"STATIC",closeDialogText(items,ticketTotal()),24,20,512,145,SS_LEFT,0);
  int y=172;
  HWND save=dlgCtrl(d,L"BUTTON",L"Oui, fermer (sauvegarder)",24,y,512,56,BS_DEFPUSHBUTTON|WS_TABSTOP,2002);
  SendMessageW(save,WM_SETFONT,(WPARAM)g_fontBig,TRUE); y+=66;
  if(items>0){
    HWND att=dlgCtrl(d,L"BUTTON",L"Mettre le ticket en attente et fermer",24,y,512,52,BS_PUSHBUTTON|WS_TABSTOP,2003);
    SendMessageW(att,WM_SETFONT,(WPARAM)g_fontB,TRUE); y+=62;
  }
  HWND ca=dlgCtrl(d,L"BUTTON",L"Annuler",24,y,512,52,BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL);
  SendMessageW(ca,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  SetFocus(save);
  return d;
}
static void requestClose(){
  if(g_closing||!g_hwnd) return;
  g_closing=true;
  DlgState st; HWND d=makeCloseDlg(&st); runDlg(d,&st);
  if(!st.ok){ g_closing=false; return; } // Annuler : on reste ouvert
  if(st.result==L"2003") mettreEnAttente();
  ws err; bool ok=doBackup(err);
  g_closeBackupTried=true;
  if(ok){
    msg(L"Sauvegarde faite :\n"+g_db.get(L"derniere_sauvegarde_lieu")+
        (err.empty()?ws(L""):L"\n"+err)+L"\n\nLa caisse va se fermer.",L"Fermeture");
  }else{
    if(!confirm(L"Sauvegarde impossible :\n"+err+L"\n\nFermer quand même ?")){
      g_closing=false; g_closeBackupTried=false; return;
    }
  }
  DestroyWindow(g_hwnd);
}
// Plein ecran <-> fenetre reduite (barre de titre + boutons reduire/fermer).
static void setFullscreen(bool fs){
  if(!g_hwnd) return;
  g_fullscreen=fs;
  int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
  if(fs){
    SetWindowLongPtrW(g_hwnd,GWL_STYLE,WS_POPUP|WS_VISIBLE);
    SetWindowPos(g_hwnd,HWND_TOP,0,0,sw,sh,SWP_FRAMECHANGED|SWP_SHOWWINDOW);
  }else{
    int W=std::min(1024,std::max(640,sw-40)),H=std::min(768,std::max(480,sh-60));
    SetWindowLongPtrW(g_hwnd,GWL_STYLE,WS_OVERLAPPEDWINDOW|WS_VISIBLE);
    SetWindowPos(g_hwnd,HWND_TOP,(sw-W)/2,(sh-H)/2,W,H,SWP_FRAMECHANGED|SWP_SHOWWINDOW);
  }
  buildScreen(); SetFocus(g_hwnd);
}
static bool promptKeypad(const ws& title,const ws& initial,bool allowPercent,ws& out){
  DlgState st; HWND d=makeDlg(title,360,520,&st);
  st.display=dlgCtrl(d,L"EDIT",initial,20,16,320,54,WS_BORDER|ES_RIGHT|ES_READONLY,100);
  SendMessageW(st.display,WM_SETFONT,(WPARAM)g_fontBig,TRUE);
  const wchar_t* keys[]={L"1",L"2",L"3",L"4",L"5",L"6",L"7",L"8",L"9",L"C",L"0",L"⌫"};
  for(int i=0;i<12;i++){ int id=i<9?3001+i:(i==9?3010:(i==10?3000:3011));
    HWND b=dlgCtrl(d,L"BUTTON",keys[i],20+(i%3)*110,86+(i/3)*76,100,66,BS_PUSHBUTTON|WS_TABSTOP,id);
    SendMessageW(b,WM_SETFONT,(WPARAM)g_fontBig,TRUE); }
  int y=86+4*76;
  if(allowPercent){ HWND b=dlgCtrl(d,L"BUTTON",L"% (pourcentage)",20,y,320,52,BS_PUSHBUTTON|WS_TABSTOP,3012);
    SendMessageW(b,WM_SETFONT,(WPARAM)g_fontB,TRUE); y+=62; }
  HWND ok=dlgCtrl(d,L"BUTTON",L"OK",20,y,155,56,BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK);
  HWND ca=dlgCtrl(d,L"BUTTON",L"Annuler",185,y,155,56,BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL);
  SendMessageW(ok,WM_SETFONT,(WPARAM)g_fontBig,TRUE); SendMessageW(ca,WM_SETFONT,(WPARAM)g_fontB,TRUE);
  runDlg(d,&st); if(st.ok) out=st.result; return st.ok;
}
static void remiseDialog(){
  ws v; if(!promptKeypad(L"Remise (% ou DA)",g_remiseDetail,true,v)) return;
  v=trim(v);
  if(!v.empty()&&v[v.size()-1]!=L'%'&&toInt(v,-1)<0){ msg(L"Remise invalide : écrivez par exemple 10% ou 100."); return; }
  g_remiseDetail=v; InvalidateRect(g_hwnd,NULL,FALSE);
}
static void attenteListDialog(){
  if(g_db.attentes.empty()){ msg(L"Aucun ticket en attente."); return; }
  DlgState st; HWND d=makeDlg(L"Tickets en attente",440,340,&st);
  st.list=dlgCtrl(d,L"LISTBOX",L"",16,14,400,230,WS_BORDER|WS_VSCROLL|LBS_NOTIFY,100);
  for(auto&a:g_db.attentes){ int items=0; for(auto&l:a.lignes)items+=l.qte;
    ws s=fmt(L"%s — %d article(s) — %s",a.dateHeure.substr(11,5).c_str(),items,money(a.total).c_str());
    SendMessageW(st.list,LB_ADDSTRING,0,(LPARAM)s.c_str()); st.ids.push_back(a.id); }
  SendMessageW(st.list,LB_SETCURSEL,0,0);
  dlgCtrl(d,L"BUTTON",L"Rappeler",16,260,120,36,BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK);
  dlgCtrl(d,L"BUTTON",L"Supprimer",146,260,120,36,BS_PUSHBUTTON|WS_TABSTOP,2001);
  dlgCtrl(d,L"BUTTON",L"Fermer",296,260,120,36,BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL);
  runDlg(d,&st); if(!st.ok||st.result.empty()) return;
  bool del=st.result.compare(0,4,L"del:")==0; int id=toInt(del?st.result.substr(4):st.result);
  for(size_t i=0;i<g_db.attentes.size();i++) if(g_db.attentes[i].id==id){
    if(!del){ if(!g_ticket.empty()&&!confirm(L"Le ticket en cours sera remplacé. Continuer ?")) return;
      g_ticket=g_db.attentes[i].lignes; g_remiseDetail=g_db.attentes[i].remiseDetail; g_undo.clear(); syncRecuEnabled(); }
    g_db.attentes.erase(g_db.attentes.begin()+i); saveDb(); break; }
  InvalidateRect(g_hwnd,NULL,FALSE);
}
static void calcDialog(){
  ws expr; if(!promptText(L"Calculatrice",L"Écrivez un calcul simple, ex. 350*2+100",L"",expr)) return;
  // tiny evaluator: numbers + - * / parentheses
  std::string s=toU8(expr); const char* p=s.c_str(); std::function<double()> parseE,parseT,parseF;
  parseF=[&]()->double{ while(*p==' ')p++; if(*p=='('){ p++; double v=parseE(); if(*p==')')p++; return v; }
    if(*p=='-'){ p++; return -parseF(); } char* e; double v=strtod(p,&e); p=e; return v; };
  parseT=[&]()->double{ double v=parseF(); while(true){ while(*p==' ')p++; if(*p=='*'){p++;v*=parseF();} else if(*p=='/'){p++;double d=parseF(); v=d?v/d:0;} else break; } return v; };
  parseE=[&]()->double{ double v=parseT(); while(true){ while(*p==' ')p++; if(*p=='+'){p++;v+=parseT();} else if(*p=='-'){p++;v-=parseT();} else break; } return v; };
  double r=parseE(); msg(fmt(L"%s = %.2f",expr.c_str(),r),L"Calculatrice");
}
static bool pinLogin(){
  if(g_db.get(L"pin_actif",L"0")!=L"1") return true;
  bool any=false; for(auto&u:g_db.users) if(!u.hash.empty()) any=true;
  if(!any) return true;
  for(int tries=0;tries<3;tries++){
    ws pin; if(!promptKeypad(L"Code PIN",L"",false,pin)) return false;
    for(auto&u:g_db.users){ if(u.hash.empty()) continue;
      if(sha256hex(toU8(u.sel)+":"+toU8(pin))==toU8(u.hash)){ g_userName=u.nom; g_isAdmin=u.role==L"admin"; return true; } }
    msg(L"Code PIN incorrect.");
  }
  return false;
}

// ---------- commands ----------
static Vente* venteById(int id){ for(auto&v:g_db.ventes) if(v.id==id) return &v; return NULL; }
static void onCommand(int id,int code,HWND ctrl){
  if(id>=ID_TABLE0&&id<ID_TABLE0+8){ saveCurrentTable(); g_aTable=true; g_table=id-ID_TABLE0+1; int i=g_table-1;
    g_ticket=g_db.tableOcc[i]?g_db.tables[i].lignes:std::vector<Ligne>();
    g_remiseDetail=g_db.tableOcc[i]?g_db.tables[i].remiseDetail:L"";
    g_ticketNumero=g_db.tableOcc[i]?g_db.tables[i].numero:0; buildScreen(); return; }
  if(id>=ID_KB_KEY){ kbPress(id-ID_KB_KEY); return; }
  if(id>=ID_KB_OPEN){ openKb(GetDlgItem(g_hwnd,id-ID_KB_OPEN),id-ID_KB_OPEN); return; }
  switch(id){
  case ID_G_AUTOSTART: { bool on=IsDlgButtonChecked(g_hwnd,ID_G_AUTOSTART)==BST_CHECKED; ws err;
    if(!setAutostart(on,err)){ CheckDlgButton(g_hwnd,ID_G_AUTOSTART,on?BST_UNCHECKED:BST_CHECKED); msg(err); }
    else msg(on?L"La caisse démarrera automatiquement avec Windows.":L"La caisse ne démarrera plus avec Windows.");
    break; }
  case ID_RECU_PAD: { if(g_ticket.empty()) break; ws v; if(promptKeypad(L"Montant reçu (DA)",g_recu?ctrlText(g_recu):L"",false,v)&&g_recu){
      SetWindowTextW(g_recu,v.c_str()); InvalidateRect(g_hwnd,NULL,FALSE); } break; }
  case ID_PRIX_PAD: { ws v; HWND e=GetDlgItem(g_hwnd,ID_P_PRIX);
      if(promptKeypad(L"Prix (DA)",ctrlText(e),false,v)) SetWindowTextW(e,v.c_str()); break; }
  case ID_SCROLL_UP: if(g_list) SendMessageW(g_list,WM_VSCROLL,SB_PAGEUP,0); break;
  case ID_SCROLL_DOWN: if(g_list) SendMessageW(g_list,WM_VSCROLL,SB_PAGEDOWN,0); break;
  case ID_BTN_TABLE: case ID_BTN_EMPORTER: {
    saveCurrentTable(); g_aTable=(id==ID_BTN_TABLE); if(g_aTable&&!g_table)g_table=1;
    if(g_aTable){ int i=g_table-1; g_ticket=g_db.tableOcc[i]?g_db.tables[i].lignes:std::vector<Ligne>();
      g_remiseDetail=g_db.tableOcc[i]?g_db.tables[i].remiseDetail:L""; g_ticketNumero=g_db.tableOcc[i]?g_db.tables[i].numero:0; }
    else { g_ticket.clear(); g_remiseDetail.clear(); g_ticketNumero=0; }
    buildScreen(); break; }
  case ID_BTN_CUISINE: { if(g_ticket.empty()){ msg(L"Le ticket est vide."); break; }
    if(!g_ticketNumero) g_ticketNumero=g_db.nextTicket++; saveCurrentTable(); saveDb();
    ws e; if(printKitchen(g_ticket,g_aTable?g_table:0,g_ticketNumero,e)) msg(L"Ticket cuisine envoyé (58 mm, sans logo, sans boissons).");
    else msg(L"Cuisine : "+e); break; }
  case ID_BTN_REPRINT_LAST: { Vente* last=NULL; for(auto&v:g_db.ventes) if(!v.annulee) last=&v;
    if(!last){ msg(L"Aucun ticket à réimprimer."); break; } ws e;
    if(printVente(*last,e)) msg(L"Dernier ticket réimprimé."); else msg(e); break; }
  case ID_J_CLOTURE: { if(!g_isAdmin){ msg(L"Clôture réservée à l'administrateur."); break; }
    if(g_db.get(L"jour_cloture")==todayStr()){ if(confirm(L"Rouvrir la journée ?")){ g_db.set(L"jour_cloture",L""); saveDb(); buildScreen(); } break; }
    if(!confirm(L"Clôturer la journée ? Les ventes seront bloquées jusqu'à réouverture par l'Admin.")) break;
    Cloture c; c.date=todayStr(); c.dateHeure=nowStr(); c.utilisateur=g_userName;
    for(auto&v:g_db.ventes) if(v.dateHeure.substr(0,10)==c.date){ if(v.annulee)c.annulations++; else {c.tickets++;c.ca+=v.total;c.remises+=v.remise;} }
    c.fond=toInt(g_db.get(L"fond_caisse",L"0")); c.especes=c.fond+c.ca;
    c.achats=(int)achatsTotalPeriode(g_db,c.date,c.date); g_db.clotures.push_back(c);
    g_db.set(L"jour_cloture",c.date); saveDb(); ws e; doBackup(e); buildScreen();
    msg(fmt(L"Journée clôturée.\nTickets : %d\nCA : %s\nAchats : %s\nBilan : %s",c.tickets,money(c.ca).c_str(),money(c.achats).c_str(),money(c.ca-c.achats).c_str())); break; }
  case ID_J_RESET: { if(!g_isAdmin){ msg(L"Remise à zéro réservée à l'administrateur."); break; }
    if(!confirm(L"Remise à zéro du compte ?\n\nEffacés : ventes, achats, attentes, tables, fond, clôtures.\nGardés : produits/prix, stock, utilisateurs/PIN, réglages.\nUne sauvegarde est faite avant.")) break;
    ws pin; bool anyPin=false; for(auto&u:g_db.users) if(u.role==L"admin"&&!u.hash.empty()) anyPin=true;
    if(anyPin){ if(!promptKeypad(L"PIN Admin — remise à zéro",L"",false,pin)) break;
      bool ok=false; for(auto&u:g_db.users) if(u.role==L"admin"&&sha256hex(toU8(u.sel)+":"+toU8(pin))==toU8(u.hash)) ok=true;
      if(!ok){ msg(L"PIN Admin incorrect. Rien n'a été effacé."); break; } }
    ws e; doBackup(e);
    g_db.ventes.clear(); g_db.achats.clear(); g_db.attentes.clear(); g_db.clotures.clear();
    for(int i=0;i<8;i++){ g_db.tableOcc[i]=false; g_db.tables[i]=Attente(); }
    g_db.set(L"fond_caisse",L"0"); g_db.set(L"jour_cloture",L""); g_db.nextTicket=1; g_db.nextVente=1;
    ticketClear(); saveDb(); buildScreen(); msg(L"Compte remis à zéro. Ticket suivant : N° 1."); break; }
  case ID_BTN_VALIDER: validerVente(); break;
  case ID_BTN_ANNULER:
    if(!g_ticket.empty()&&confirm(L"Annuler le ticket en cours ?")){ ticketClear(); InvalidateRect(g_hwnd,NULL,FALSE); } break;
  case ID_BTN_REMISE: remiseDialog(); break;
  case ID_BTN_ATTENTE: mettreEnAttente(); break;
  case ID_BTN_ATT_LIST: attenteListDialog(); break;
  case ID_Q500: case ID_Q1000: case ID_Q2000:
    if(g_recu&&!g_ticket.empty()){ int add=id==ID_Q500?500:id==ID_Q1000?1000:2000;
      SetWindowTextW(g_recu,fmt(L"%d",quickCashAdd(toInt(ctrlText(g_recu),0),add)).c_str());
      InvalidateRect(g_hwnd,NULL,FALSE); } break;
  case ID_SEARCH: if(code==EN_CHANGE){ g_selTile=0; InvalidateRect(g_hwnd,NULL,FALSE); } break;
  case ID_RECU: if(code==EN_CHANGE) InvalidateRect(g_hwnd,NULL,FALSE); break;
  case ID_J_SEARCH: fillJournal(); break;
  case ID_J_DETAIL: { int s=listSel(); if(s>=0&&s<(int)g_listIds.size()){ Vente* v=venteById(g_listIds[s]); if(v){
      ws o=fmt(L"Ticket n°%d — %s %s\nVendeur : %s\n\n",v->id,dateFr(v->dateHeure.substr(0,10)).c_str(),v->dateHeure.substr(11,5).c_str(),v->vendeur.c_str());
      for(auto&l:v->lignes){ o+=fmt(L"%d × %s — %s\n",l.qte,l.nom.c_str(),money(l.prix*l.qte).c_str());
        if(!l.composition.empty()) o+=L"    "+l.composition+L"\n"; }
      if(v->remise) o+=fmt(L"Remise %s : -%s\n",v->remiseDetail.c_str(),money(v->remise).c_str());
      o+=fmt(L"\nTOTAL : %s\nReçu : %s\nMonnaie : %s%s",money(v->total).c_str(),money(v->recu).c_str(),money(v->monnaie).c_str(),v->annulee?L"\n\nVENTE ANNULÉE":L"");
      msg(o,L"Détail du ticket"); } } break; }
  case ID_J_REPRINT: { int s=listSel(); if(s>=0&&s<(int)g_listIds.size()){ Vente* v=venteById(g_listIds[s]); if(v){
      ws e; if(printVente(*v,e)) msg(L"Ticket envoyé à l'imprimante."); else msg(L"Impression impossible : "+e); } } break; }
  case ID_J_CANCEL: { if(!g_isAdmin){ msg(L"Annulation réservée à l'administrateur."); break; }
    int s=listSel(); if(s>=0&&s<(int)g_listIds.size()){ Vente* v=venteById(g_listIds[s]); if(v&&!v->annulee){
      if(confirm(fmt(L"Annuler la vente n°%d (%s) ?",v->id,money(v->total).c_str()))){ v->annulee=true; saveDb(); fillJournal(); } } } break; }
  case ID_J_FOND: { ws v; if(promptText(L"Fond de caisse",L"Fond de caisse du matin (DA) :",g_db.get(L"fond_caisse",L"0"),v)){
      g_db.set(L"fond_caisse",fmt(L"%d",std::max(0,toInt(v)))); saveDb(); msg(L"Fond de caisse enregistré : "+money(toInt(v))); } break; }
  case ID_J_DELETE: { if(!g_isAdmin){ msg(L"Suppression réservée à l'administrateur."); break; }
    int s=listSel(); if(s<0||s>=(int)g_listIds.size()){ msg(L"Choisissez d'abord une vente dans la liste."); break; }
    Vente* v=venteById(g_listIds[s]); if(!v) break;
    int items=0; for(auto&l:v->lignes) items+=l.qte;
    ws q=fmt(L"Supprimer définitivement la vente n°%d ?\n\nDate : %s à %s\nVendeur : %s\nArticles : %d\nTotal : %s%s\n\nEn cas d'erreur seulement. Une sauvegarde est faite avant la suppression.",
      v->id,dateFr(v->dateHeure.substr(0,10)).c_str(),v->dateHeure.substr(11,5).c_str(),v->vendeur.c_str(),items,
      money(v->total).c_str(),v->annulee?L" (annulée)":L"");
    if(confirm(q)){ ws e; doBackup(e); // safety sauvegarde before deletion (never blocks)
      ws err; if(venteDelete(g_db,g_listIds[s],g_isAdmin,err)){ saveDb(); fillJournal(); msg(L"Vente supprimée."); }
      else msg(err); } break; }
  case ID_P_NEW: g_editProdId=0; g_editPhoto.clear();
    SetWindowTextW(GetDlgItem(g_hwnd,ID_P_NOM),L""); SetWindowTextW(GetDlgItem(g_hwnd,ID_P_PRIX),L"");
    for(int i=0;i<5;i++) CheckDlgButton(g_hwnd,ID_P_CAT0+i,i==0?BST_CHECKED:BST_UNCHECKED);
    CheckDlgButton(g_hwnd,ID_P_ACTIF,BST_CHECKED);
    SetWindowTextW(GetDlgItem(g_hwnd,ID_P_COMPO),L"");
    SetWindowTextW(GetDlgItem(g_hwnd,ID_R_TEXT),L"Photo : (aucune — icône cadeau pour un pack)"); SetFocus(GetDlgItem(g_hwnd,ID_P_NOM)); break;
  case ID_P_M50: case ID_P_P50: { HWND e=GetDlgItem(g_hwnd,ID_P_PRIX); int v=toInt(ctrlText(e),0)+(id==ID_P_P50?50:-50);
    if(v<0)v=0; SetWindowTextW(e,fmt(L"%d",v).c_str()); break; }
  case ID_P_SAVEPRIX: { if(!g_isAdmin){ msg(L"Réservé à l'administrateur."); break; }
    if(!g_editProdId){ msg(L"Choisissez d'abord un produit existant dans la liste."); break; }
    Produit* p=g_db.prodById(g_editProdId); if(!p) break;
    ws txt=trim(ctrlText(GetDlgItem(g_hwnd,ID_P_PRIX)));
    bool digits=!txt.empty(); for(size_t i=0;i<txt.size();i++) if(!iswdigit(txt[i])) digits=false;
    int v=toInt(txt,0);
    if(!digits||v<=0){ msg(L"Prix invalide : entrez un montant entier supérieur à 0 DA."); break; }
    int old=p->prix; p->prix=v; saveDb(); fillProduits();
    msg(fmt(L"Prix de « %s » : %s → %s.\nLe nouveau prix vaut pour les prochaines ventes.",p->nom.c_str(),money(old).c_str(),money(v).c_str())); break; }
  case ID_P_SAVE: { if(!g_isAdmin){ msg(L"Réservé à l'administrateur."); break; }
    ws nom=trim(ctrlText(GetDlgItem(g_hwnd,ID_P_NOM)));
    ws txt=trim(ctrlText(GetDlgItem(g_hwnd,ID_P_PRIX)));
    bool digits=!txt.empty(); for(size_t i=0;i<txt.size();i++) if(!iswdigit(txt[i])) digits=false;
    int prix=toInt(txt,0); int cat=0; for(int i=0;i<5;i++) if(IsDlgButtonChecked(g_hwnd,ID_P_CAT0+i)==BST_CHECKED) cat=i;
    bool actif=IsDlgButtonChecked(g_hwnd,ID_P_ACTIF)==BST_CHECKED;
    if(nom.empty()){ msg(L"Entrez le nom du produit."); break; }
    if(!digits||prix<=0){ msg(L"Prix invalide : montant entier supérieur à 0 DA."); break; }
    ws compo=trim(ctrlText(GetDlgItem(g_hwnd,ID_P_COMPO)));
    if(g_editProdId){ Produit* p=g_db.prodById(g_editProdId); if(p){ p->nom=nom;p->prix=prix;p->categorie=cat;p->actif=actif;p->image=g_editPhoto;p->composition=compo; } }
    else { Produit p; p.id=g_db.nextProd++; p.nom=nom;p.prix=prix;p.categorie=cat;p.actif=actif;p.image=g_editPhoto;p.composition=compo;
      int mx=0; for(auto&q:g_db.produits) mx=std::max(mx,q.ordre); p.ordre=mx+1; g_db.produits.push_back(p); g_editProdId=p.id; }
    saveDb(); fillProduits(); msg(L"Produit enregistré : "+nom+L" ("+CATEGORIES[cat]+L")"); break; }
  case ID_P_PHOTO: { wchar_t file[MAX_PATH]={0}; OPENFILENAMEW ofn; memset(&ofn,0,sizeof ofn);
    ofn.lStructSize=sizeof ofn; ofn.hwndOwner=g_hwnd; ofn.lpstrFilter=L"Images\0*.jpg;*.jpeg;*.png;*.bmp\0Tous\0*.*\0";
    ofn.lpstrFile=file; ofn.nMaxFile=MAX_PATH; ofn.Flags=OFN_FILEMUSTEXIST;
    if(GetOpenFileNameW(&ofn)){ ws src=file; size_t pos=src.find_last_of(L"\\/");
      ws name=pos==ws::npos?src:src.substr(pos+1);
      ws dir=g_dataDir+L"\\photos"; ensureDir(dir); ws dst=dir+L"\\"+name;
      if(CopyFileW(src.c_str(),dst.c_str(),FALSE)){ g_editPhoto=dst;
        SetWindowTextW(GetDlgItem(g_hwnd,ID_R_TEXT),(L"Photo : "+name).c_str()); }
      else msg(L"Copie de la photo impossible."); } break; }
  case ID_S_ADD: { ws nom=trim(ctrlText(GetDlgItem(g_hwnd,ID_S_NOM))); if(nom.empty()){ msg(L"Entrez le nom de l'ingrédient."); break; }
    Ingredient g; g.id=g_db.nextIng++; g.nom=nom; g.unite=trim(ctrlText(GetDlgItem(g_hwnd,ID_S_UNITE)));
    if(g.unite.empty())g.unite=L"kg"; g.seuil=toDbl(ctrlText(GetDlgItem(g_hwnd,ID_S_SEUIL)));
    g_db.stock.push_back(g); saveDb(); fillStock(); break; }
  case ID_S_IN: case ID_S_OUT: { int s=listSel(); if(s<0||s>=(int)g_listIds.size()){ msg(L"Choisissez un ingrédient."); break; }
    double q=toDbl(ctrlText(GetDlgItem(g_hwnd,ID_S_QTE))); if(q<=0){ msg(L"Quantité invalide."); break; }
    for(auto&g:g_db.stock) if(g.id==g_listIds[s]){ g.qte+=id==ID_S_IN?q:-q; if(g.qte<0)g.qte=0; }
    saveDb(); fillStock(); break; }
  case ID_S_DEL: { int s=listSel(); if(s>=0&&s<(int)g_listIds.size()&&confirm(L"Supprimer cet ingrédient ?")){
      for(size_t i=0;i<g_db.stock.size();i++) if(g_db.stock[i].id==g_listIds[s]) g_db.stock.erase(g_db.stock.begin()+i);
      saveDb(); fillStock(); } break; }
  case ID_ST_TAB0: case ID_ST_TAB0+1: case ID_ST_TAB0+2:
    g_stockTab=id-ID_ST_TAB0; g_editAchatId=0; buildScreen(); break;
  case ID_A_QTE: case ID_A_PRIX: if(code==EN_CHANGE) achatTotalLabel(); break;
  case ID_A_PAD: { ws v; HWND e=GetDlgItem(g_hwnd,ID_A_PRIX);
      if(promptKeypad(L"Prix unitaire (DA)",ctrlText(e),false,v)){ SetWindowTextW(e,v.c_str()); achatTotalLabel(); } break; }
  case ID_A_NEW: g_editAchatId=0; buildScreen(); break;
  case ID_A_ADD: { if(!g_isAdmin){ msg(L"Achats réservés à l'administrateur (lecture seule pour les vendeurs)."); break; }
    Achat a=achatFormRead(); ws err;
    if(IsDlgButtonChecked(g_hwnd,ID_A_MODE0+1)==BST_CHECKED&&!a.ingredientId){ msg(L"Choisissez l'ingrédient de stock."); break; }
    if(achatAdd(g_db,a,err)){ saveDb(); g_editAchatId=0; buildScreen();
      msg(L"Achat ajouté : "+a.article+L" — "+money(achatTotalCalc(a.qte,a.prixUnitaire))); }
    else msg(err); break; }
  case ID_A_EDIT: { if(!g_isAdmin){ msg(L"Réservé à l'administrateur."); break; }
    int sel=listSel(); int idA=g_editAchatId;
    if(sel>=0&&sel<(int)g_listIds.size()) idA=g_listIds[sel];
    if(!idA){ msg(L"Choisissez un achat dans la liste."); break; }
    Achat a=achatFormRead(); ws err;
    if(IsDlgButtonChecked(g_hwnd,ID_A_MODE0+1)==BST_CHECKED&&!a.ingredientId){ msg(L"Choisissez l'ingrédient de stock."); break; }
    if(achatEdit(g_db,idA,a,err)){ saveDb(); g_editAchatId=0; buildScreen(); msg(L"Achat modifié."); }
    else msg(err); break; }
  case ID_A_DEL: { if(!g_isAdmin){ msg(L"Réservé à l'administrateur."); break; }
    int sel=listSel(); if(sel<0||sel>=(int)g_listIds.size()){ msg(L"Choisissez un achat dans la liste."); break; }
    if(confirm(L"Supprimer cet achat ? (le stock sera corrigé si c'était un achat au stock)")){
      ws err; if(achatDelete(g_db,g_listIds[sel],err)){ saveDb(); g_editAchatId=0; buildScreen(); } else msg(err); } break; }
  case ID_H_JOUR: case ID_H_SEM: case ID_H_MOIS:
    g_histDays=id==ID_H_JOUR?1:id==ID_H_SEM?7:30; buildScreen(); break;
  case ID_H_GO: { ws q=trim(ctrlText(GetDlgItem(g_hwnd,ID_H_SEARCH)));
    time_t now=time(NULL); struct tm* lt=localtime(&now); lt->tm_hour=0;lt->tm_min=0;lt->tm_sec=0;
    time_t start=mktime(lt)-(g_histDays-1)*86400; struct tm* st=localtime(&start);
    ws from=fmt(L"%04d-%02d-%02d",st->tm_year+1900,st->tm_mon+1,st->tm_mday);
    fillAchatsList(from,todayStr(),q);
    SetWindowTextW(GetDlgItem(g_hwnd,ID_R_TEXT),bilanText(from,todayStr()).c_str()); break; }
  case ID_R_JOUR: case ID_R_SEM: case ID_R_MOIS:
    SetWindowTextW(GetDlgItem(g_hwnd,ID_R_TEXT),rapportText(id==ID_R_JOUR?1:id==ID_R_SEM?7:30).c_str()); break;
  case ID_G_SETPIN: { if(!g_isAdmin){ msg(L"Réservé à l'administrateur."); break; }
    HWND uc=GetDlgItem(g_hwnd,ID_G_USER); int s=SendMessageW(uc,CB_GETCURSEL,0,0);
    ws pin=trim(ctrlText(GetDlgItem(g_hwnd,ID_G_PINEDIT)));
    if(s<0||s>=(int)g_db.users.size()) break;
    if(pin.size()<4){ msg(L"PIN trop court : 4 chiffres minimum."); break; }
    char salt[17]; srand((unsigned)time(NULL)^GetTickCount());
    for(int i=0;i<16;i++) salt[i]="0123456789abcdef"[rand()%16]; salt[16]=0;
    g_db.users[s].sel=toW(salt); g_db.users[s].hash=toW(sha256hex(std::string(salt)+":"+toU8(pin)));
    saveDb(); SetWindowTextW(GetDlgItem(g_hwnd,ID_G_PINEDIT),L"");
    msg(L"PIN défini pour "+g_db.users[s].nom+L"."); break; }
  case ID_G_SAVEFOND: g_db.set(L"fond_caisse",fmt(L"%d",std::max(0,toInt(ctrlText(GetDlgItem(g_hwnd,ID_G_FOND))))));
    saveDb(); msg(L"Fond de caisse enregistré."); break;
  case ID_G_TESTPRINT: { Vente v; v.dateHeure=nowStr(); v.vendeur=g_userName;
    Ligne l; l.nom=L"Ticket test"; l.prix=0; l.qte=1; v.lignes.push_back(l); v.total=0;
    ws e; int w=SendMessageW(GetDlgItem(g_hwnd,ID_G_WIDTH),CB_GETCURSEL,0,0)==1?58:80;
    wchar_t pn[256]={0}; GetWindowTextW(GetDlgItem(g_hwnd,ID_G_PRINTER),pn,255);
    if(rawToPrinter(pn,ticketEscPos(v,w,false),e)) msg(L"Ticket test envoyé à l'imprimante.");
    else msg(L"Impression test impossible : "+e+L"\nVérifiez : imprimante 237B ESC/POS, câble USB, papier thermique 58mm, pilote Windows 7 installé."); break; }
  case ID_G_TESTDRAWER: { // save current drawer settings first, then test
    int s=SendMessageW(GetDlgItem(g_hwnd,ID_G_DRAWER),CB_GETCURSEL,0,0);
    const wchar_t* vals[]={L"off",L"printer",L"com",L"manual"};
    g_db.set(L"tiroir_mode",vals[std::max(0,std::min(3,s))]);
    g_db.set(L"tiroir_com",trim(ctrlText(GetDlgItem(g_hwnd,ID_G_COM))));
    wchar_t pn[256]={0}; GetWindowTextW(GetDlgItem(g_hwnd,ID_G_PRINTER),pn,255); g_db.set(L"imprimante",pn);
    saveDb(); ws e; if(drawerKick(e)) msg(L"Tiroir ouvert (signal envoyé)."); else msg(e); break; }
  case ID_G_BACKUP: { ws e; bool ok=doBackup(e);
    if(ok) msg(L"Sauvegarde faite :\n"+g_db.get(L"derniere_sauvegarde_lieu")+(e.empty()?ws(L""):L"\n"+e)); else msg(e);
    buildScreen(); break; }
  case ID_G_RESTORE: { wchar_t file[MAX_PATH]={0}; OPENFILENAMEW ofn; memset(&ofn,0,sizeof ofn);
    ofn.lStructSize=sizeof ofn; ofn.hwndOwner=g_hwnd;
    ofn.lpstrFilter=L"Sauvegardes caisse (caisse-win7.dat dans le dossier d'archive)\0caisse-win7.dat;caisse-xp-*.dat;*.dat\0Tous\0*.*\0";
    ofn.lpstrFile=file; ofn.nMaxFile=MAX_PATH; ofn.Flags=OFN_FILEMUSTEXIST;
    ws initDir=localBackupDir(); ofn.lpstrInitialDir=initDir.c_str();
    if(GetOpenFileNameW(&ofn)){
      if(confirm(L"Restaurer cette sauvegarde ? Les données et photos actuelles seront remplacées (une copie de sécurité complète est gardée avant).")){
        ws err; if(restoreBackupFile(file,err)){ msg(L"Sauvegarde restaurée (données + photos)."); goScreen(SCR_VENTE); }
        else msg(err); } } break; }
  case ID_G_BACKDIR: { BROWSEINFOW bi; memset(&bi,0,sizeof bi); bi.hwndOwner=g_hwnd;
    bi.lpszTitle=L"Choisissez le dossier de sauvegarde (clé USB…)"; bi.ulFlags=BIF_RETURNONLYFSDIRS;
    LPITEMIDLIST pidl=SHBrowseForFolderW(&bi);
    if(pidl){ wchar_t path[MAX_PATH]; if(SHGetPathFromIDListW(pidl,path)){ g_db.set(L"dossier_sauvegarde",path); saveDb(); buildScreen(); }
      CoTaskMemFree(pidl); } break; }
  case ID_G_SAVE: { if(!g_isAdmin){ msg(L"Réglages réservés à l'administrateur."); break; }
    g_db.set(L"pin_actif",IsDlgButtonChecked(g_hwnd,ID_G_PIN)==BST_CHECKED?L"1":L"0");
    g_db.set(L"impression_active",IsDlgButtonChecked(g_hwnd,ID_G_PRINT)==BST_CHECKED?L"1":L"0");
    wchar_t pn[256]={0}; GetWindowTextW(GetDlgItem(g_hwnd,ID_G_PRINTER),pn,255); g_db.set(L"imprimante",pn);
    g_db.set(L"largeur_rouleau",SendMessageW(GetDlgItem(g_hwnd,ID_G_WIDTH),CB_GETCURSEL,0,0)==1?L"58":L"80");
    int s=SendMessageW(GetDlgItem(g_hwnd,ID_G_DRAWER),CB_GETCURSEL,0,0);
    const wchar_t* vals[]={L"off",L"printer",L"com",L"manual"};
    g_db.set(L"tiroir_mode",vals[std::max(0,std::min(3,s))]);
    g_db.set(L"tiroir_com",trim(ctrlText(GetDlgItem(g_hwnd,ID_G_COM))));
    saveDb(); msg(L"Réglages enregistrés."); break; }
  }
  (void)code;(void)ctrl;
}

// ---------- main window ----------
static void handleHit(int action,int arg){
  switch(action){
  case A_NAV: goScreen((Screen)arg); break;
  case A_CLOSE: requestClose(); break;
  case A_INFO: goScreen(SCR_INFO); break;
  case A_CALC: calcDialog(); break;
  case A_CAT: g_cat=arg; g_selTile=0; if(g_search)SetWindowTextW(g_search,L""); InvalidateRect(g_hwnd,NULL,FALSE); break;
  case A_TILE: { std::vector<Produit*> vp=visibleProduits();
    for(size_t i=0;i<vp.size();i++) if(vp[i]->id==arg) g_selTile=i;
    ticketAdd(g_db.prodById(arg)); InvalidateRect(g_hwnd,NULL,FALSE); break; }
  case A_TILE_PLUS: if(arg>=0&&arg<(int)g_ticket.size()){ g_ticket[arg].qte++; saveCurrentTable(); } InvalidateRect(g_hwnd,NULL,FALSE); break;
  case A_THEME: g_db.set(L"theme",g_db.get(L"theme",L"jour")==L"nuit"?L"jour":L"nuit"); saveDb(); buildScreen(); break;
  case A_TILE_MINUS: if(arg>=0&&arg<(int)g_ticket.size()){ if(--g_ticket[arg].qte<=0) g_ticket.erase(g_ticket.begin()+arg); saveCurrentTable(); } InvalidateRect(g_hwnd,NULL,FALSE); break;
  }
}
static bool focusInEdit(){ HWND f=GetFocus(); wchar_t cls[64]={0}; if(f) GetClassNameW(f,cls,63); return wcscmp(cls,L"Edit")==0; }
static LRESULT CALLBACK WndProc(HWND h,UINT m,WPARAM w,LPARAM l){
  switch(m){
  case WM_CREATE: SetTimer(h,1,1000,NULL); return 0;
  case WM_TIMER: { RECT rc; GetClientRect(h,&rc); RECT top={0,0,rc.right,56}; InvalidateRect(h,&top,FALSE); return 0; }
  case WM_SIZE: if(g_hwnd) buildScreen(); return 0;
  case WM_ERASEBKGND: return 1;
  case WM_PAINT: { PAINTSTRUCT ps; HDC dc=BeginPaint(h,&ps);
    RECT rc; GetClientRect(h,&rc); int W=rc.right,H=rc.bottom;
    HDC mem=CreateCompatibleDC(dc); HBITMAP bmp=CreateCompatibleBitmap(dc,W,H);
    HBITMAP old=(HBITMAP)SelectObject(mem,bmp);
    { Graphics g(mem); g.SetSmoothingMode(SmoothingModeAntiAlias);
      g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
      g_hits.clear(); paintHeaderSidebar(g,W,H);
      if(g_screen==SCR_VENTE) paintVente(g,W,H);
      else if(g_screen==SCR_INFO) paintInfo(g,W,H);
      else { const wchar_t* titles[]={L"",L"Journal des ventes",L"Produits",L"Stock",L"Rapports",L"Réglages",L""};
        panelTitle(g,W,g_screen==SCR_STOCK?(g_stockTab==1?L"Achats du jour":g_stockTab==2?L"Historique des achats":L"Stock"):titles[g_screen]);
        RectF r(140,108,(float)W-148,(float)H-118); SolidBrush sb(Color(235,248,251,249)); roundRect(g,r,16,&sb,NULL); }
    }
    BitBlt(dc,0,0,W,H,mem,0,0,SRCCOPY);
    SelectObject(mem,old); DeleteObject(bmp); DeleteDC(mem); EndPaint(h,&ps); return 0; }
  case WM_LBUTTONDOWN: { int x=GET_X_LPARAM(l),y=GET_Y_LPARAM(l);
    for(auto&ht:g_hits) if(x>=ht.r.left&&x<ht.r.right&&y>=ht.r.top&&y<ht.r.bottom){ handleHit(ht.action,ht.arg); break; }
    return 0; }
  case WM_COMMAND: onCommand(LOWORD(w),HIWORD(w),(HWND)l); return 0;
  case WM_CLOSE: requestClose(); return 0;
  case WM_SYSCOMMAND:
    if((w&0xFFF0)==SC_CLOSE){ requestClose(); return 0; }
    break;
  case WM_SYSKEYDOWN:
    if(w==VK_F4){ requestClose(); return 0; } // Alt+F4, meme en plein ecran popup
    break;
  case WM_NOTIFY: { NMHDR* nm=(NMHDR*)l;
    if(nm->code==LVN_ITEMCHANGED&&g_screen==SCR_PRODUITS) produitFormFromSelection();
    if(nm->code==LVN_ITEMCHANGED&&g_screen==SCR_STOCK&&g_stockTab==1){
      int sel=listSel(); if(sel>=0&&sel<(int)g_listIds.size())
        for(auto&a:g_db.achats) if(a.id==g_listIds[sel]) achatFormFill(a); }
    return 0; }
  case WM_KEYDOWN: {
    bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
    if(w==VK_F1){ goScreen(SCR_VENTE); return 0; }
    if(w==VK_F2){ goScreen(SCR_JOURNAL); return 0; }
    if(w==VK_F3){ goScreen(SCR_PRODUITS); return 0; }
    if(w==VK_F4){ goScreen(SCR_STOCK); return 0; }
    if(w==VK_F5){ goScreen(SCR_RAPPORTS); return 0; }
    if(w==VK_F9){ calcDialog(); return 0; }
    if(w==VK_F12){ goScreen(SCR_REGLAGES); return 0; }
    if(w==VK_ESCAPE){
      ws q=(g_screen==SCR_VENTE&&g_search)?trim(ctrlText(g_search)):L"";
      switch(escAction(g_kbTarget!=NULL,g_screen==SCR_VENTE,!q.empty(),!g_ticket.empty())){
        case ESC_CLOSE_KB: closeKb(true); break;
        case ESC_CLEAR_SEARCH: SetWindowTextW(g_search,L""); SetFocus(h); InvalidateRect(h,NULL,FALSE); break;
        case ESC_CANCEL_TICKET:
          if(confirm(L"Annuler le ticket en cours ?")) ticketClear();
          InvalidateRect(h,NULL,FALSE); break;
        case ESC_TOGGLE_WINDOW: setFullscreen(!g_fullscreen); break;
      }
      return 0; }
    if(g_screen!=SCR_VENTE) break;
    if(ctrl&&w>='1'&&w<='5'){ g_cat=w-'1'; g_selTile=0; if(g_search)SetWindowTextW(g_search,L""); InvalidateRect(h,NULL,FALSE); return 0; }
    if(ctrl&&w=='F'){ if(g_search){ SetFocus(g_search); SendMessageW(g_search,EM_SETSEL,0,-1); } return 0; }
    if(ctrl&&w=='Z'&&!focusInEdit()){ if(!g_undo.empty()){ ticketRemoveOne(g_undo.back()); g_undo.pop_back(); InvalidateRect(h,NULL,FALSE); } return 0; }
    if(w==VK_F6){ if(g_recu&&!g_ticket.empty()){ SetFocus(g_recu); SendMessageW(g_recu,EM_SETSEL,0,-1); } return 0; }
    if(w==VK_F7){ remiseDialog(); return 0; }
    if(w==VK_F8){ if(!g_ticket.empty()) mettreEnAttente(); else attenteListDialog(); return 0; }
    if(w==VK_NEXT||w==VK_PRIOR){ g_cat=(g_cat+(w==VK_NEXT?1:4))%5; g_selTile=0; if(g_search)SetWindowTextW(g_search,L""); InvalidateRect(h,NULL,FALSE); return 0; }
    if(w==VK_RETURN){ validerVente(); return 0; }
    if(focusInEdit()) break;
    std::vector<Produit*> vp=visibleProduits(); int n=vp.size();
    if(w==VK_TAB){ if(n){ bool shift=(GetKeyState(VK_SHIFT)&0x8000)!=0; g_selTile=(g_selTile+(shift?n-1:1))%n; InvalidateRect(h,NULL,FALSE); } return 0; }
    if(w==VK_RIGHT&&n){ g_selTile=(g_selTile+1)%n; InvalidateRect(h,NULL,FALSE); return 0; }
    if(w==VK_LEFT&&n){ g_selTile=(g_selTile+n-1)%n; InvalidateRect(h,NULL,FALSE); return 0; }
    if(w==VK_DOWN&&n){ int c=g_selTile%4; int cand=g_selTile+4; g_selTile=cand<n?cand:c; if(g_selTile>=n)g_selTile=n-1; InvalidateRect(h,NULL,FALSE); return 0; }
    if(w==VK_UP&&n){ int c=g_selTile%4; if(g_selTile>=4) g_selTile-=4; else { int last=c; while(last+4<n)last+=4; g_selTile=last; } InvalidateRect(h,NULL,FALSE); return 0; }
    if((w==VK_SPACE||w==VK_ADD||w==VK_OEM_PLUS)&&n){ ticketAdd(vp[g_selTile]); InvalidateRect(h,NULL,FALSE); return 0; }
    if((w==VK_SUBTRACT||w==VK_OEM_MINUS)&&n){ ticketRemoveOne(vp[g_selTile]->id); InvalidateRect(h,NULL,FALSE); return 0; }
    if(w>='A'&&w<='Z'&&g_search){ SetFocus(g_search); wchar_t ch=(wchar_t)w; ws s; s+=ch; SetWindowTextW(g_search,s.c_str());
      SendMessageW(g_search,EM_SETSEL,1,1); g_selTile=0; InvalidateRect(h,NULL,FALSE); return 0; }
    break; }
  case WM_DESTROY: { if(!g_closeBackupTried){ ws e; doBackup(e); } PostQuitMessage(0); return 0; }
  }
  return DefWindowProcW(h,m,w,l);
}
// ---------- selftest ----------
static int selftest(const ws& dir){
  g_dataDir=dir; ensureDir(dir); DeleteFileW(dataFile().c_str()); DeleteFileW((dataFile()+L".bak").c_str()); DeleteFileW(sqliteFile().c_str()); DeleteFileW((sqliteFile()+L"-wal").c_str()); DeleteFileW((sqliteFile()+L"-shm").c_str());
  std::string log; int fails=0;
  #define CHECK(cond,name) do{ bool _c=(cond); log+=std::string(_c?"OK  ":"FAIL")+" "+name+"\n"; if(!_c)fails++; }while(0)
  CHECK(loadDb(),"seed load");
  CHECK(fileExists(sqliteFile()),"sqlite: caisse-win7.db cree");
  { Db sq; CHECK(loadDbFrom(sqliteFile(),sq)&&sq.produits.size()==20,"sqlite: relecture 20 produits + integrity_check"); }
  CHECK(std::string(sqlite3_libversion()).size()>0,"sqlite: amalgamation embarquee (aucune DLL)");
  CHECK(g_db.produits.size()==20,"20 produits, Tacos M supprime");
  int cats[5]={0,0,0,0,0}; for(auto&p:g_db.produits)cats[p.categorie]++;
  CHECK(cats[0]==7&&cats[1]==2&&cats[2]==6&&cats[3]==5&&cats[4]==0,"categories 7/2/6/5/0 pack vide");
  CHECK(g_db.achats.empty(),"achats vides au depart");
  CHECK(g_db.get(L"largeur_rouleau")==L"58"&&g_db.get(L"imprimante")==L"237B","papier 58mm imprimante 237B");
  { ws e; Achat bad; bad.article=L"Électricité"; bad.qte=1; bad.prixUnitaire=4000;
    CHECK(!achatAdd(g_db,bad,e),"electricite/eau/loyer refuses dans Achats"); }
  { std::vector<Ligne> ls; Ligne a; a.nom=L"Tacos shawarma (L)"; a.qte=1; a.prix=650; ls.push_back(a);
    Ligne d; d.nom=L"Canettes"; d.qte=2; d.prix=100; ls.push_back(d);
    std::string k=kitchenEscPos(ls,2,125,58);
    CHECK(k.find("TABLE 2")!=std::string::npos&&k.find("125")!=std::string::npos,"cuisine: TABLE 2 + numero");
    CHECK(k.find("Canettes")==std::string::npos&&k.find("650")==std::string::npos&&k.find("CUISINE")==std::string::npos,
      "cuisine: sans boissons, sans prix, sans mot cuisine"); }
  // cumulative quick cash: 3600 total, +2000 twice = 4000, monnaie 400
  int recu=quickCashAdd(quickCashAdd(0,2000),2000);
  CHECK(recu==4000&&recu-3600==400,"especes cumulatives +2000+2000=4000 monnaie 400");
  CHECK(quickCashAdd(quickCashAdd(quickCashAdd(0,2000),1000),500)==3500,"especes 2000+1000+500=3500");
  // monnaie : ticket vide (total 0) => 0 meme si recu tape (bug video iDiPOS)
  CHECK(monnaieCalc(0,10)==0&&monnaieCalc(0,100)==0&&monnaieCalc(0,1000)==0&&monnaieCalc(0,10000)==0,
    "monnaie ticket vide = 0 (recu 10/100/1000/10000)");
  CHECK(monnaieCalc(3600,4000)==400&&monnaieCalc(3600,3600)==0&&monnaieCalc(3600,2000)==0,
    "monnaie = max(0, recu-total)");
  // V2.3.6 : Reçu vide = montant exact, VALIDER passe (photo iDiPOS 350 DA)
  { int r=-1;
    CHECK(recuResolve(350,L"",r)&&r==350&&monnaieCalc(350,r)==0,
      "recu vide: validation exacte 350, recu=350, monnaie 0");
    CHECK(recuResolve(350,L"   ",r)&&r==350,"recu espaces: validation exacte");
    CHECK(!recuResolve(350,L"200",r)&&r==200,"recu tape 200 < 350: insuffisant");
    CHECK(!recuResolve(350,L"0",r),"recu tape 0: insuffisant (pas vide)");
    CHECK(recuResolve(350,L"350",r)&&r==350&&monnaieCalc(350,r)==0,"recu tape exact 350");
    CHECK(recuResolve(350,L"500",r)&&r==500&&monnaieCalc(350,r)==150,"recu tape 500: monnaie 150"); }
  // ticket imprime : telephone + pied Merci / Bon appetit tout en bas
  { Vente vt; vt.dateHeure=L"2026-12-19 12:00:00"; vt.vendeur=L"Admin"; vt.total=350; vt.recu=500; vt.monnaie=150;
    Ligne lt; lt.nom=L"Sandwich shawarma"; lt.prix=350; lt.qte=1; vt.lignes.push_back(lt);
    vt.numero=125; vt.table=2; std::string tk=ticketEscPos(vt,58,false);
    size_t pTel=tk.find("0552568615"),pBien=tk.find("Bienvenue chez SHAWARMA +213 !"),pMerci=tk.find("Merci de votre visite !"),pBon=tk.find("Bon appetit !");
    CHECK(pTel!=std::string::npos,"ticket: telephone 0552568615 imprime");
    CHECK(pBien!=std::string::npos&&pMerci!=std::string::npos&&pBon!=std::string::npos&&pBien<pMerci&&pMerci<pBon,
      "ticket pied: Soyez les bienvenus ! / Merci de votre visite ! / Bon appetit !"); }
  // pack: one price, free composition, one line, history
  Produit pack; pack.id=g_db.nextProd++; pack.nom=L"Pack semaine"; pack.prix=1200; pack.categorie=4;
  pack.composition=L"2× Sandwich shawarma + 1 Plat Arabia + 2 Boissons + Sauce toumia"; pack.ordre=99;
  g_db.produits.push_back(pack);
  // sale: sandwich 350 + tacos mixte 700 + canettes 100 = 1150, remise 10% -> 1035
  std::vector<Ligne> ls;
  for(auto&p:g_db.produits) if(p.nom==L"Sandwich shawarma"||p.nom==L"Tacos mixte"||p.nom==L"Canettes"){
    Ligne l; l.produitId=p.id;l.nom=p.nom;l.prix=p.prix;l.qte=1; ls.push_back(l); }
  CHECK(lignesTotal(ls)==1150,"total brut 1150");
  CHECK(remiseCalc(1150,L"10%")==115,"remise 10% = 115");
  Vente v; v.id=g_db.nextVente++; v.dateHeure=nowStr(); v.vendeur=L"Admin"; v.lignes=ls;
  v.remise=115; v.remiseDetail=L"10%"; v.total=1035; v.recu=2000; v.monnaie=965;
  g_db.ventes.push_back(v);
  // pack sale as ONE line
  Vente vp; vp.id=g_db.nextVente++; vp.dateHeure=nowStr(); vp.vendeur=L"Admin";
  { Ligne l; l.produitId=pack.id; l.nom=pack.nom; l.prix=pack.prix; l.qte=1; l.composition=pack.composition; vp.lignes.push_back(l); }
  vp.total=1200; vp.recu=2000; vp.monnaie=800; g_db.ventes.push_back(vp);
  CHECK(vp.lignes.size()==1&&vp.total==1200,"pack vendu en 1 ligne a 1200");
  Attente a; a.id=g_db.nextAtt++; a.dateHeure=nowStr(); a.lignes=vp.lignes; a.total=1200; g_db.attentes.push_back(a);
  // achats: depense libre 2x500=1000 sans stock
  ws err;
  Achat a1; a1.date=todayStr(); a1.article=L"Emballage carton"; a1.categorie=L"Emballage";
  a1.qte=2; a1.unite=L"carton"; a1.prixUnitaire=500;
  CHECK(achatAdd(g_db,a1,err),"achat depense libre ajoute");
  CHECK(g_db.achats.back().total==1000,"achat libre total 2x500=1000");
  // achat au stock: poulet 2kg x 900, cout moyen pondere
  Ingredient* poulet=NULL; for(auto&g:g_db.stock) if(g.nom==L"Poulet shawarma") poulet=&g;
  poulet->qte=2; poulet->coutMoyen=800;
  Achat a2; a2.date=todayStr(); a2.article=L"Poulet shawarma"; a2.categorie=L"Ingrédients";
  a2.qte=2; a2.unite=L"kg"; a2.prixUnitaire=900; a2.ingredientId=poulet->id;
  CHECK(achatAdd(g_db,a2,err),"achat au stock ajoute");
  CHECK(poulet->qte==4&&poulet->coutMoyen==850,"stock 4kg cout moyen pondere 850");
  // bilan: ventes 10000 - achats 3500 = +6500 (add sales/achats to reach exact figures today)
  long caNow=ventesCaPeriode(g_db,todayStr(),todayStr());
  long achNow=achatsTotalPeriode(g_db,todayStr(),todayStr());
  Vente vx; vx.id=g_db.nextVente++; vx.dateHeure=nowStr(); vx.vendeur=L"Admin";
  vx.total=(int)(10000-caNow); vx.recu=vx.total; g_db.ventes.push_back(vx);
  Achat a3; a3.date=todayStr(); a3.article=L"Divers test"; a3.categorie=L"Autre";
  a3.qte=1; a3.unite=L"pièce"; a3.prixUnitaire=(double)(3500-achNow);
  CHECK(achatAdd(g_db,a3,err),"achat complement bilan");
  CHECK(ventesCaPeriode(g_db,todayStr(),todayStr())==10000,"ventes jour 10000");
  CHECK(achatsTotalPeriode(g_db,todayStr(),todayStr())==3500,"achats jour 3500");
  CHECK(ventesCaPeriode(g_db,todayStr(),todayStr())-achatsTotalPeriode(g_db,todayStr(),todayStr())==6500,"bilan ventes-achats +6500");
  // edit/delete achat au stock: reversal, consumed refusal
  int a2id=0; for(auto&x:g_db.achats) if(x.article==L"Poulet shawarma") a2id=x.id;
  Achat a2edit=a2; a2edit.qte=3; // 3kg x900
  CHECK(achatEdit(g_db,a2id,a2edit,err),"edition achat au stock");
  for(auto&g:g_db.stock) if(g.nom==L"Poulet shawarma") poulet=&g;
  CHECK(poulet->qte==5,"stock apres edition 5kg");
  poulet->qte=1; // simulate consumption
  CHECK(!achatDelete(g_db,a2id,err),"suppression refusee si stock consomme");
  poulet->qte=5;
  CHECK(achatDelete(g_db,a2id,err),"suppression achat au stock");
  CHECK(poulet->qte==2,"stock revenu a 2kg apres suppression");
  // price changes + history preserved (sandwich 350, pack 1200)
  Produit* sw=NULL; for(auto&p:g_db.produits) if(p.nom==L"Sandwich shawarma") sw=&p;
  sw->prix=400;
  for(auto&p:g_db.produits) if(p.id==pack.id) p.prix=1300;
  // attached photo for backup test
  ensureDir(dir+L"\\photos");
  writeFileAtomic(dir+L"\\photos\\pack-test.jpg","FAKEJPEGDATA");
  for(auto&p:g_db.produits) if(p.id==pack.id) p.image=dir+L"\\photos\\pack-test.jpg";
  saveDb();
  Db db2; CHECK(loadDbFrom(sqliteFile(),db2),"sqlite: reload apres ventes/achats");
  { std::string data; Db dl; CHECK(readFileStr(dataFile(),data)&&parseDb(data,dl)&&dl.ventes.size()==db2.ventes.size(),"legacy .dat export coherent avec sqlite"); }
  bool hist=false,histPack=false;
  for(auto&vv:db2.ventes) for(auto&l:vv.lignes){
    if(l.nom==L"Sandwich shawarma"&&l.prix==350) hist=true;
    if(l.nom==L"Pack semaine"&&l.prix==1200&&l.composition.find(L"2×")!=ws::npos) histPack=true; }
  CHECK(hist,"historique prix 350 preserve apres changement a 400");
  CHECK(histPack,"historique pack 1200 + composition preservee apres prix 1300");
  CHECK(db2.attentes.size()==1&&db2.attentes[0].lignes.size()==1&&!db2.attentes[0].lignes[0].composition.empty(),"attente pack + composition persiste");
  CHECK(db2.achats.size()==2,"achats persistes (2 apres suppression)");
  // sauvegarde complete (donnees + photos), restauration
  g_db=db2;
  CHECK(doBackup(err),"sauvegarde automatique locale");
  ws arch=g_db.get(L"derniere_sauvegarde_lieu");
  CHECK(!arch.empty()&&fileExists(arch+L"\\caisse-win7.db")&&fileExists(arch+L"\\caisse-win7.dat"),"archive contient sqlite .db + export .dat");
  CHECK(fileExists(arch+L"\\photos\\pack-test.jpg"),"archive contient les photos jointes");
  DeleteFileW((dir+L"\\photos\\pack-test.jpg").c_str());
  // add a product after backup, restore must remove it and bring photo back
  Produit extra; extra.id=g_db.nextProd++; extra.nom=L"Produit apres sauvegarde"; extra.prix=100; extra.categorie=0;
  g_db.produits.push_back(extra); saveDb();
  CHECK(restoreBackupFile(arch+L"\\caisse-win7.db",err),"restauration archive sqlite");
  CHECK(fileExists(dir+L"\\photos\\pack-test.jpg"),"photo restauree");
  bool extraGone=true,packBack=false;
  for(auto&p:g_db.produits){ if(p.nom==L"Produit apres sauvegarde") extraGone=false;
    if(p.nom==L"Pack semaine"&&p.prix==1300) packBack=true; }
  CHECK(extraGone&&packBack,"restauration: etat sauvegarde retrouve (pack 1300)");
  // migration ancien format (v1, 4 categories, sans composition/achats)
  std::string old="SHAWARMA213-CAISSE-WIN7-1\nMETA	22	2	1	9\nREG	pin_actif	0\n";
  old+=toU8(L"PROD	1	350	0	0	1	Sandwich shawarma	01.jpg\n");
  old+=toU8(L"USER	Admin	admin		\n");
  old+=toU8(L"VENTE	1	350	500	150	0	0	2026-12-18 10:00:00	Admin	\n");
  old+=toU8(L"VLIG	1	1	350	1	Sandwich shawarma\n");
  old+=toU8(L"ING	1	3.000	5.000	Poulet shawarma	kg\n");
  old+=toU8(L"CLOT	1	350	0	0	2000	2350	2026-12-18	2026-12-18 22:00:00	Admin\n");
  Db dbOld; CHECK(parseDb(old,dbOld),"migration ancien format parse");
  CHECK(dbOld.produits.size()==1&&dbOld.ventes.size()==1&&dbOld.ventes[0].total==350&&dbOld.achats.empty()
    &&dbOld.clotures.size()==1&&dbOld.stock.size()==1,"migration sans perte, achats vides");
  // V2.3.3 : plus de cloture/verrouillage. dbOld a une ancienne CLOT le 2026-12-18 :
  // achat + vente sur ce jour doivent passer, suppression d'achat aussi.
  { Achat ac; ac.date=L"2026-12-18"; ac.article=L"Apres cloture"; ac.categorie=L"Autre";
    ac.qte=1; ac.unite=L"piece"; ac.prixUnitaire=300;
    CHECK(achatAdd(dbOld,ac,err),"jour anciennement cloture: achat accepte");
    int acid=dbOld.achats.back().id;
    Vente vc; vc.id=dbOld.nextVente++; vc.dateHeure=L"2026-12-18 23:30:00"; vc.vendeur=L"Admin";
    vc.total=700; vc.recu=700; dbOld.ventes.push_back(vc);
    CHECK(ventesCaPeriode(dbOld,L"2026-12-18",L"2026-12-18")==1050,"jour anciennement cloture: vente acceptee (350+700)");
    CHECK(achatDelete(dbOld,acid,err),"jour anciennement cloture: suppression achat acceptee"); }
  // V2.3.3 : suppression d'une vente erronee (admin seulement)
  { CHECK(!g_db.ventes.empty(),"suppression vente: ventes presentes");
    int delId=g_db.ventes[0].id; int delTotal=g_db.ventes[0].annulee?0:g_db.ventes[0].total;
    ws delDay=g_db.ventes[0].dateHeure.substr(0,10);
    long caBefore=ventesCaPeriode(g_db,delDay,delDay);
    double stockBefore=0; for(auto&g:g_db.stock) stockBefore+=g.qte;
    size_t attBefore=g_db.attentes.size(); size_t nBefore=g_db.ventes.size();
    CHECK(!venteDelete(g_db,delId,false,err),"vendeur ne peut pas supprimer une vente");
    CHECK(g_db.ventes.size()==nBefore,"vente intacte apres refus vendeur");
    CHECK(venteDelete(g_db,delId,true,err),"admin supprime la vente erronee");
    CHECK(g_db.ventes.size()==nBefore-1,"vente retiree du journal");
    CHECK(ventesCaPeriode(g_db,delDay,delDay)==caBefore-delTotal,"rapports/bilan recalcules apres suppression");
    double stockAfter=0; for(auto&g:g_db.stock) stockAfter+=g.qte;
    CHECK(stockAfter==stockBefore,"stock inchange (pas de deduction recette en edition XP)");
    CHECK(g_db.attentes.size()==attBefore,"tickets en attente intacts apres suppression");
    CHECK(!venteDelete(g_db,delId,true,err),"double suppression refusee (introuvable)"); }
  // clavier tactile : insertion, retour, majuscule, accent, espace
  CHECK(kbInsertText(L"tacos",5,L" mixte")==L"tacos mixte","clavier insertion + espace");
  CHECK(kbInsertText(L"poulet",0,L"é")==L"époulet","clavier accent é");
  CHECK(kbBackspaceText(L"tacos",5)==L"taco","clavier retour arriere");
  CHECK(kbBackspaceText(L"",0)==L"","clavier retour sur vide");
  CHECK(kbShiftChar(L'a')==L'A'&&kbShiftChar(L'é')==L'É',"clavier majuscules + accents");
  { int nkeys=0; std::vector<std::vector<KbKey> > rows=kbRows();
    bool azerty=false,accents=false;
    for(auto&r:rows){ nkeys+=(int)r.size();
      if(r.size()>5&&r[0].insert==L"a"&&r[1].insert==L"z"&&r[2].insert==L"e") azerty=true;
      for(auto&k:r) if(k.insert==L"é"||k.insert==L"ç") accents=true; }
    CHECK(azerty&&accents&&nkeys>=50,"clavier AZERTY + accents, 50+ touches"); }
  // démarrage avec Windows : raccourci + marqueur choix
  g_startupDir=dir+L"\\startup-test";
  CHECK(setAutostart(true,err)&&autostartEnabled(),"autostart active: raccourci cree");
  CHECK(!fileExists(autostartMarker()),"autostart active: pas de marqueur off");
  CHECK(setAutostart(false,err)&&!autostartEnabled(),"autostart desactive: raccourci retire");
  CHECK(fileExists(autostartMarker()),"autostart desactive: marqueur memorise pour mise a jour");
  CHECK(setAutostart(true,err)&&autostartEnabled()&&!fileExists(autostartMarker()),"autostart reactive");
  g_startupDir.clear();
  // V2.3.5 fermeture : Echap garde ses roles, sinon bascule fenetre
  CHECK(escAction(true,true,true,true)==ESC_CLOSE_KB,"echap: clavier tactile ferme d'abord");
  CHECK(escAction(false,true,true,true)==ESC_CLEAR_SEARCH,"echap: recherche effacee avant ticket");
  CHECK(escAction(false,true,false,true)==ESC_CANCEL_TICKET,"echap: annulation ticket (confirmation)");
  CHECK(escAction(false,true,false,false)==ESC_TOGGLE_WINDOW,"echap vente libre: plein ecran <-> fenetre");
  CHECK(escAction(false,false,false,true)==ESC_TOGGLE_WINDOW,"echap autre ecran: plein ecran <-> fenetre");
  { ws t0=closeDialogText(0,0),t1=closeDialogText(2,700);
    CHECK(t0.find(L"Fermer la caisse ?")!=ws::npos&&t0.find(L"sauvegarde complète")!=ws::npos
      &&t0.find(L"ticket en cours")==ws::npos,"dialogue fermeture: sauvegarde explicite, pas d'alerte sans ticket");
    CHECK(t1.find(L"ticket en cours (2 article(s), 700 DA)")!=ws::npos
      &&t1.find(L"mettre en attente")!=ws::npos,"dialogue fermeture: alerte ticket en cours + attente"); }
  // sauvegarde a la fermeture (meme chemin que Sauvegarder et fermer)
  { ws e2; CHECK(doBackup(e2),"sauvegarde a la fermeture");
    ws arch2=g_db.get(L"derniere_sauvegarde_lieu");
    CHECK(!g_db.get(L"derniere_sauvegarde_dt").empty()&&fileExists(arch2+L"\\caisse-win7.dat"),
      "sauvegarde fermeture: archive + date enregistrees"); }

  // migration legacy .dat -> SQLite (ancienne installation V1.0.0)
  { ws mig=dir+L"\\migration-test"; ensureDir(mig); ws keep=g_dataDir; g_dataDir=mig;
    DeleteFileW(sqliteFile().c_str()); DeleteFileW((sqliteFile()+L"-wal").c_str()); DeleteFileW((sqliteFile()+L"-shm").c_str());
    Db legacy; seedDb(legacy); Vente lv; lv.id=legacy.nextVente++; lv.numero=legacy.nextTicket++; lv.total=650; lv.recu=1000; lv.monnaie=350;
    lv.dateHeure=nowStr(); lv.vendeur=L"Admin"; Ligne ll; ll.nom=L"Tacos shawarma (L)"; ll.prix=650; ll.qte=1; lv.lignes.push_back(ll);
    legacy.ventes.push_back(lv);
    CHECK(writeFileAtomic(dataFile(),serializeDb(legacy)),"migration: ancien .dat ecrit");
    CHECK(loadDb()&&fileExists(sqliteFile())&&g_db.ventes.size()==1&&g_db.ventes[0].total==650,
      "migration: .dat V1.0.0 converti en SQLite sans perte");
    g_dataDir=keep; loadDb(); }
  // 1000 operations mixtes persistees en SQLite, relecture + bilan exact
  { long ca0=0,ach0=0; for(auto&v:g_db.ventes) if(!v.annulee)ca0+=v.total; for(auto&a:g_db.achats)ach0+=a.total;
    int nv0=(int)g_db.ventes.size(),na0=(int)g_db.achats.size();
    for(int i=0;i<500;i++){ Vente v; v.id=g_db.nextVente++; v.numero=g_db.nextTicket++; v.total=550; v.recu=1000; v.monnaie=450;
      v.dateHeure=nowStr(); v.vendeur=L"Admin"; Ligne l; l.nom=L"Tacos shawarma (M)"; l.prix=550; l.qte=1; v.lignes.push_back(l);
      g_db.ventes.push_back(v); }
    for(int i=0;i<500;i++){ Achat a; a.id=g_db.nextAchat++; a.date=todayStr(); a.article=L"Emballage"; a.categorie=L"Emballage";
      a.qte=1; a.unite=L"piece"; a.prixUnitaire=100; a.total=100; g_db.achats.push_back(a); }
    CHECK(saveDb(),"sqlite: 1000 operations sauvegardees (500 ventes + 500 achats)");
    Db big; CHECK(loadDbFrom(sqliteFile(),big),"sqlite: relecture apres 1000 operations");
    long ca1=0,ach1=0; for(auto&v:big.ventes) if(!v.annulee)ca1+=v.total; for(auto&a:big.achats)ach1+=a.total;
    CHECK((int)big.ventes.size()==nv0+500&&(int)big.achats.size()==na0+500&&ca1-ca0==275000&&ach1-ach0==50000,
      "sqlite: bilan exact apres 1000 operations (+275000 ventes, +50000 achats)"); }
  CHECK(sha256hex("abc")=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","sha256 PIN");
  log+=fails?"SELFTEST FAIL\n":"SELFTEST OK\n";
  writeFileAtomic(dir+L"\\selftest.txt",log);
  return fails?1:0;
  #undef CHECK
}
static HWND g_shotDlg=NULL;
static bool g_shotWholeWindow=false;
static bool saveScreenshot(const ws& path,int W,int H){
  if(g_shotWholeWindow){ RECT wr; GetWindowRect(g_hwnd,&wr); W=wr.right-wr.left; H=wr.bottom-wr.top; }
  HDC dc=GetDC(g_hwnd); HDC mem=CreateCompatibleDC(dc);
  HBITMAP bmp=CreateCompatibleBitmap(dc,W,H); HBITMAP old=(HBITMAP)SelectObject(mem,bmp);
  // Screen capture first: PrintWindow+redraw hid the child controls.
  bool captured=false;
  { POINT tl; tl.x=0; tl.y=0;
    if(g_shotWholeWindow){ RECT wr; GetWindowRect(g_hwnd,&wr); tl.x=wr.left; tl.y=wr.top; }
    else ClientToScreen(g_hwnd,&tl);
    HDC screen=GetDC(NULL);
    if(screen){ captured=BitBlt(mem,0,0,W,H,screen,tl.x,tl.y,SRCCOPY)!=0; ReleaseDC(NULL,screen); } }
  if(!captured){ PrintWindow(g_hwnd,mem,0);
  { Graphics g(mem); g.SetSmoothingMode(SmoothingModeAntiAlias); g_hits.clear();
    paintHeaderSidebar(g,W,H);
    if(g_screen==SCR_VENTE) paintVente(g,W,H); else if(g_screen==SCR_INFO) paintInfo(g,W,H);
    else { const wchar_t* titles[]={L"",L"Journal des ventes",L"Produits",L"Stock",L"Rapports",L"Réglages",L""};
      panelTitle(g,W,g_screen==SCR_STOCK?(g_stockTab==1?L"Achats du jour":g_stockTab==2?L"Historique des achats":L"Stock"):titles[g_screen]);
      RectF r(140,108,(float)W-148,(float)H-118); SolidBrush sb(Color(235,248,251,249)); roundRect(g,r,16,&sb,NULL); } } }
  if(g_shotDlg&&!captured){ RECT dr,mr; GetWindowRect(g_shotDlg,&dr); GetWindowRect(g_hwnd,&mr);
    int dw=dr.right-dr.left,dh=dr.bottom-dr.top;
    HDC ddc=CreateCompatibleDC(dc); HBITMAP dbmp=CreateCompatibleBitmap(dc,dw,dh);
    HBITMAP dold=(HBITMAP)SelectObject(ddc,dbmp);
    PrintWindow(g_shotDlg,ddc,0);
    BitBlt(mem,dr.left-mr.left,dr.top-mr.top,dw,dh,ddc,0,0,SRCCOPY);
    SelectObject(ddc,dold); DeleteObject(dbmp); DeleteDC(ddc); }
  Bitmap out(bmp,NULL); CLSID clsid;
  UINT num=0,size=0; GetImageEncodersSize(&num,&size); std::vector<BYTE> buf(size);
  GetImageEncoders(num,size,(ImageCodecInfo*)&buf[0]);
  bool ok=false;
  for(UINT i=0;i<num;i++){ ImageCodecInfo* ci=(ImageCodecInfo*)&buf[0]+i;
    if(wcscmp(ci->MimeType,L"image/png")==0){ clsid=ci->Clsid; ok=out.Save(path.c_str(),&clsid,NULL)==Ok; } }
  SelectObject(mem,old); DeleteObject(bmp); DeleteDC(mem); ReleaseDC(g_hwnd,dc);
  return ok;
}
int WINAPI wWinMain(HINSTANCE hInst,HINSTANCE,LPWSTR,int){
  g_hInst=hInst;
  wchar_t exe[MAX_PATH]; GetModuleFileNameW(NULL,exe,MAX_PATH);
  g_exeDir=exe; size_t pos=g_exeDir.find_last_of(L"\\/"); if(pos!=ws::npos) g_exeDir=g_exeDir.substr(0,pos);
  g_assetsDir=g_exeDir+L"\\assets";
  if(!fileExists(g_assetsDir)) g_assetsDir=g_exeDir+L"\\..\\assets"; // dev layout
  int argc=0; LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
  ws mode=argc>1?argv[1]:L"";
  GdiplusStartupInput gi; GdiplusStartup(&g_gdip,&gi,NULL);
  // private Inter fonts (OFL), fallback Tahoma
  AddFontResourceExW((g_assetsDir+L"\\fonts\\Inter-Regular.ttf").c_str(),FR_PRIVATE,NULL);
  AddFontResourceExW((g_assetsDir+L"\\fonts\\Inter-SemiBold.ttf").c_str(),FR_PRIVATE,NULL);
  AddFontResourceExW((g_assetsDir+L"\\fonts\\Inter-Bold.ttf").c_str(),FR_PRIVATE,NULL);
  g_font=CreateFontW(-15,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Inter");
  g_fontB=CreateFontW(-16,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Inter");
  g_fontBig=CreateFontW(-22,0,0,0,FW_BOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Inter");
  g_fontSmall=CreateFontW(-13,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Inter");
  if(mode==L"--selftest"){ ws dir=argc>2?argv[2]:g_exeDir+L"\\selftest-data"; int r=selftest(dir); GdiplusShutdown(g_gdip); return r; }
  // data dir: All Users\\Application Data\\Shawarma213\\CaisseWin7 (XP) / ProgramData (Vista+)
  wchar_t appdata[MAX_PATH]={0};
  if(SHGetFolderPathW(NULL,CSIDL_COMMON_APPDATA,NULL,0,appdata)==S_OK) g_dataDir=ws(appdata)+L"\\Shawarma213\\CaisseWin7";
  else g_dataDir=g_exeDir+L"\\data";
  for(int i=1;i+1<argc;i++) if(ws(argv[i])==L"--datadir") g_dataDir=argv[i+1];
  if(mode!=L"--screenshot"&&mode!=L"--hold"){
    HANDLE mx=CreateMutexW(NULL,TRUE,L"Local\\Shawarma213CaisseWin7");
    if(mx&&GetLastError()==ERROR_ALREADY_EXISTS){
      MessageBoxW(NULL,L"La caisse est déjà ouverte.",L"Caisse Shawarma +213",MB_OK|MB_ICONINFORMATION);
      return 0;
    }
  }
  if(!loadDb()) MessageBoxW(NULL,L"Attention : la base SQLite n'a pas pu être enregistrée (droits d'écriture ?). Vérifiez le dossier de données.",L"Caisse Shawarma +213",MB_OK|MB_ICONWARNING);
  autoBackupIfNeeded();
  INITCOMMONCONTROLSEX icc; icc.dwSize=sizeof icc; icc.dwICC=ICC_LISTVIEW_CLASSES; InitCommonControlsEx(&icc);
  WNDCLASSW wc; memset(&wc,0,sizeof wc); wc.lpfnWndProc=WndProc; wc.hInstance=hInst;
  wc.hbrBackground=(HBRUSH)GetStockObject(BLACK_BRUSH); wc.lpszClassName=L"CaisseShawarmaWin7";
  wc.hCursor=LoadCursor(NULL,IDC_ARROW);
  wc.hIcon=LoadIconW(hInst,MAKEINTRESOURCEW(1));
  RegisterClassW(&wc);
  int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
  int W=sw,H=sh; DWORD style=WS_POPUP|WS_VISIBLE;
  bool shot=(mode==L"--screenshot"||mode==L"--hold");
  if(shot){ W=argc>3?toInt(argv[3],1024):1024; H=argc>4?toInt(argv[4],768):768; style=WS_OVERLAPPEDWINDOW|WS_VISIBLE;
    if(argc>5){ ws s=argv[5];
      if(s==L"journal")g_screen=SCR_JOURNAL; else if(s==L"produits")g_screen=SCR_PRODUITS;
      else if(s==L"stock")g_screen=SCR_STOCK; else if(s==L"rapports")g_screen=SCR_RAPPORTS;
      else if(s==L"reglages")g_screen=SCR_REGLAGES; else if(s==L"info")g_screen=SCR_INFO;
      else if(s==L"pack"){ g_screen=SCR_VENTE; g_cat=4; }
      else if(s==L"achats"){ g_screen=SCR_STOCK; g_stockTab=1; }
      else if(s==L"historique"){ g_screen=SCR_STOCK; g_stockTab=2; }
      else if(s==L"journal-suppr"){ g_screen=SCR_JOURNAL; }
      else if(s==L"clavier"){ g_screen=SCR_VENTE; }
      else if(s==L"fermeture"){ g_screen=SCR_VENTE; }
      else if(s==L"fenetre"){ g_screen=SCR_VENTE; g_shotWholeWindow=true; }
      else if(s==L"clavier-achats"){ g_screen=SCR_STOCK; g_stockTab=1; } } }
  if(!shot){ // splash: logo + loading bar that fills, step by step
    WNDCLASSW swc; memset(&swc,0,sizeof swc); swc.lpfnWndProc=DefWindowProcW; swc.hInstance=hInst;
    swc.hbrBackground=(HBRUSH)GetStockObject(WHITE_BRUSH); swc.lpszClassName=L"CaisseSplash";
    RegisterClassW(&swc);
    HWND sp=CreateWindowExW(WS_EX_TOPMOST,L"CaisseSplash",L"SHAWARMA +213",WS_POPUP|WS_VISIBLE,
      (sw-520)/2,(sh-320)/2,520,320,NULL,NULL,hInst,NULL);
    HWND t1=CreateWindowExW(0,L"STATIC",L"SHAWARMA +213",WS_CHILD|WS_VISIBLE|SS_CENTER,20,50,480,44,sp,NULL,hInst,NULL);
    SendMessageW(t1,WM_SETFONT,(WPARAM)g_fontBig,TRUE);
    HWND t2=CreateWindowExW(0,L"STATIC",L"Caisse — Windows 7 SP1 32-bit",WS_CHILD|WS_VISIBLE|SS_CENTER,20,100,480,30,sp,NULL,hInst,NULL);
    SendMessageW(t2,WM_SETFONT,(WPARAM)g_fontB,TRUE);
    HWND step=CreateWindowExW(0,L"STATIC",L"Produits et prix…",WS_CHILD|WS_VISIBLE|SS_CENTER,20,180,480,28,sp,NULL,hInst,NULL);
    SendMessageW(step,WM_SETFONT,(WPARAM)g_font,TRUE);
    HWND bar=CreateWindowExW(0,PROGRESS_CLASSW,NULL,WS_CHILD|WS_VISIBLE,60,220,400,26,sp,NULL,hInst,NULL);
    SendMessageW(bar,PBM_SETRANGE,0,MAKELPARAM(0,100));
    const wchar_t* steps[]={L"Produits et prix…",L"Ventes et tables…",L"Sauvegarde du jour…",L"Prêt"};
    for(int i=0;i<=100;i+=4){ SendMessageW(bar,PBM_SETPOS,i,0);
      SetWindowTextW(step,steps[i<40?0:i<75?1:i<100?2:3]);
      MSG mm; while(PeekMessageW(&mm,NULL,0,0,PM_REMOVE)){ TranslateMessage(&mm); DispatchMessageW(&mm); }
      Sleep(28); }
    DestroyWindow(sp);
  }
  g_hwnd=CreateWindowExW(0,L"CaisseShawarmaWin7",L"Caisse Shawarma +213 — Windows 7 SP1 32-bit",style,0,0,W,H,NULL,NULL,hInst,NULL);
  if(!g_hwnd) return 1;
  buildScreen(); ShowWindow(g_hwnd,SW_SHOW); UpdateWindow(g_hwnd);
  if(shot&&argc>5&&ws(argv[5])==L"clavier"&&g_search){
    SetWindowTextW(g_search,L"tacos"); openKb(g_search,ID_SEARCH); }
  if(shot&&argc>5&&ws(argv[5])==L"journal-suppr"){
    if(g_list&&ListView_GetItemCount(g_list)>0)
      ListView_SetItemState(g_list,0,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    if(!g_db.ventes.empty()){ Vente& v=g_db.ventes.back();
      int items=0; for(auto&l:v.lignes) items+=l.qte;
      static DlgState st; HWND d=makeDlg(L"Confirmation",480,270,&st);
      dlgCtrl(d,L"STATIC",fmt(L"Supprimer définitivement la vente n°%d ?\n\nDate : %s à %s\nVendeur : %s\nArticles : %d\nTotal : %s\n\nEn cas d'erreur seulement. Une sauvegarde est faite avant la suppression.",
        v.id,dateFr(v.dateHeure.substr(0,10)).c_str(),v.dateHeure.substr(11,5).c_str(),v.vendeur.c_str(),items,money(v.total).c_str()),20,18,440,130,SS_LEFT,0);
      HWND oui=dlgCtrl(d,L"BUTTON",L"OUI",40,185,180,54,BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK);
      HWND non=dlgCtrl(d,L"BUTTON",L"NON",260,185,180,54,BS_PUSHBUTTON|WS_TABSTOP,IDCANCEL);
      SendMessageW(oui,WM_SETFONT,(WPARAM)g_fontBig,TRUE); SendMessageW(non,WM_SETFONT,(WPARAM)g_fontBig,TRUE);
      g_shotDlg=d; } }
  if(shot&&argc>5&&ws(argv[5])==L"clavier-achats"){
    HWND ae=GetDlgItem(g_hwnd,ID_A_ARTICLE);
    if(ae){ SetWindowTextW(ae,L"poulet"); openKb(ae,ID_A_ARTICLE); } }
  if(shot) g_fullscreen=false; // capture = fenetre de test
  if(shot&&argc>5&&ws(argv[5])==L"fenetre"){
    setFullscreen(false); }
  if(shot&&argc>5&&ws(argv[5])==L"fermeture"){
    if(!g_db.produits.empty()){ ticketAdd(&g_db.produits[0]); InvalidateRect(g_hwnd,NULL,FALSE); }
    static DlgState st; g_shotDlg=makeCloseDlg(&st); }
  if(mode==L"--hold"){ MSG m; while(GetMessageW(&m,NULL,0,0)>0){ TranslateMessage(&m); DispatchMessageW(&m); } return 0; }
  if(shot){ MSG m; for(int i=0;i<20;i++){ while(PeekMessageW(&m,NULL,0,0,PM_REMOVE)){ TranslateMessage(&m); DispatchMessageW(&m); } Sleep(30); }
    RECT rc; GetClientRect(g_hwnd,&rc);
    bool ok=saveScreenshot(argv[2],rc.right,rc.bottom);
    DestroyWindow(g_hwnd); GdiplusShutdown(g_gdip); return ok?0:2; }
  if(!pinLogin()){ DestroyWindow(g_hwnd); GdiplusShutdown(g_gdip); return 0; }
  buildScreen(); SetFocus(g_hwnd);
  MSG m; while(GetMessageW(&m,NULL,0,0)>0){
    // Alt+F4 et Echap doivent toujours atteindre la fenetre principale
    if(m.message==WM_SYSKEYDOWN&&m.wParam==VK_F4){
      SendMessageW(g_hwnd,WM_SYSKEYDOWN,m.wParam,m.lParam); continue; }
    if(m.message==WM_KEYDOWN&&m.wParam==VK_ESCAPE){
      SendMessageW(g_hwnd,WM_KEYDOWN,m.wParam,m.lParam); continue; }
    // let main window see vente keys before dialog navigation eats Tab/arrows
    if(m.message==WM_KEYDOWN&&g_screen==SCR_VENTE&&!focusInEdit()&&
       (m.wParam==VK_TAB||m.wParam==VK_LEFT||m.wParam==VK_RIGHT||m.wParam==VK_UP||m.wParam==VK_DOWN||
        m.wParam==VK_SPACE||m.wParam==VK_RETURN||m.wParam==VK_ESCAPE||m.wParam==VK_ADD||m.wParam==VK_SUBTRACT||
        (m.wParam>='A'&&m.wParam<='Z'))){
      SendMessageW(g_hwnd,WM_KEYDOWN,m.wParam,m.lParam); continue; }
    if(!IsDialogMessageW(g_hwnd,&m)){ TranslateMessage(&m); DispatchMessageW(&m); }
  }
  GdiplusShutdown(g_gdip);
  return (int)m.wParam;
}
