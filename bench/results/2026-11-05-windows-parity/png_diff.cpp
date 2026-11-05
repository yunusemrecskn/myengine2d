#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"
#include <cstdio>
#include <vector>
#include <algorithm>
#include <map>
int main(int argc,char**argv){int w,h,c,w2,h2,c2;auto*a=stbi_load(argv[1],&w,&h,&c,4);auto*b=stbi_load(argv[2],&w2,&h2,&c2,4);if(!a||!b||w!=w2||h!=h2)return 1;int tol=argc>3?atoi(argv[3]):1;struct D{int x,y,d;};std::vector<D> ds;std::map<int,int> cols,rows;int mnx=w,mny=h,mxx=0,mxy=0;for(int y=0;y<h;y++)for(int x=0;x<w;x++){int i=(y*w+x)*4,d=0;for(int j=0;j<4;j++)d=std::max(d,abs(a[i+j]-b[i+j]));if(d>tol){ds.push_back({x,y,d});cols[x]++;rows[y]++;mnx=std::min(mnx,x);mny=std::min(mny,y);mxx=std::max(mxx,x);mxy=std::max(mxy,y);}}printf("count=%zu bbox=%d,%d:%d,%d\n",ds.size(),mnx,mny,mxx,mxy);std::sort(ds.begin(),ds.end(),[](auto&a,auto&b){return a.d>b.d;});for(size_t k=0;k<std::min<size_t>(20,ds.size());k++){auto p=ds[k];int i=(p.y*w+p.x)*4;printf("%d,%d delta=%d GL=(%d,%d,%d,%d) VK=(%d,%d,%d,%d)\n",p.x,p.y,p.d,a[i],a[i+1],a[i+2],a[i+3],b[i],b[i+1],b[i+2],b[i+3]);}std::vector<std::pair<int,int>>rank;for(auto [x,n]:cols)rank.push_back({n,x});std::sort(rank.rbegin(),rank.rend());printf("top columns:");for(size_t k=0;k<std::min<size_t>(16,rank.size());k++)printf(" %d:%d",rank[k].second,rank[k].first);puts("");stbi_image_free(a);stbi_image_free(b);}
