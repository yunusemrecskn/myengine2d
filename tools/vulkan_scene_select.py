#!/usr/bin/env python3
"""Independent Vulkan Scene/ECS screening, with native thermal/raw/image evidence.

A core screening is diagnostic; only a complete wide, nominal run can supply
an eligible frozen reference to the Metal acceptance runner.
"""
import argparse
import itertools
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time

import metal_scene_compare as scene
import render_checks as checks
import render_suite as suite
import vulkan_compare as kernel

CONFIGURATIONS={
    'driver':{'MYENGINE_VK_DESCRIPTOR_MODE':'driver'},
    'classic':{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1'},
    'indexed':{'MYENGINE_VK_DESCRIPTOR_MODE':'indexed','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1'},
    'classic-async':{'MYENGINE_VK_DESCRIPTOR_MODE':'classic','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1','MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS':'0'},
    'indexed-async':{'MYENGINE_VK_DESCRIPTOR_MODE':'indexed','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1','MVK_CONFIG_SYNCHRONOUS_QUEUE_SUBMITS':'0'},
    'indexed-fused':{'MYENGINE_VK_DESCRIPTOR_MODE':'indexed','MYENGINE_VK_SPRITE_COLOR':'packed','MYENGINE_VK_SOLID_SPRITES':'1','MYENGINE_FUSED_BLOOM':'1'},
}


def summarize(meta,rows,images,unchanged):
    active={n for n in meta['configurations'] if all(any(i['case']==c['key'] and i['configuration']==n and i['passed'] for i in images) for c in meta['cases'])}
    expected={(c['key'],n,r) for c in meta['cases'] for n in active for r in range(meta['rounds'])}
    valid_rows=[r for r in rows if r['configuration'] in active]
    complete=bool(active) and len(valid_rows)==len(expected) and {(r['case'],r['configuration'],r['round']) for r in valid_rows}==expected and all(r.get('passed') is True for r in valid_rows)
    ranking=[]
    if complete:
        for name in active:
            values=[r['data']['frame_avg_ms'] for r in valid_rows if r['configuration']==name]
            ranking.append({'configuration':name,'geometric_frame_ms':math.exp(statistics.mean(math.log(v) for v in values))})
        ranking.sort(key=lambda v:(v['geometric_frame_ms'],v['configuration']))
    eligible=complete and unchanged and meta['profile']=='wide' and meta['cases']==scene.matrix('wide') and meta['rounds']>=3 and meta['seconds']>=2 and meta['warmup']>=.5
    return {'scope':'scene_renderer_vulkan_selection','comparison_eligible':eligible,'diagnostic_passed':complete and unchanged,
            'coverage_complete':complete,'images_passed':bool(active),'unchanged':unchanged,'ranking':ranking,
            'excluded_configurations':sorted(set(meta['configurations'])-active),
            'selected':ranking[0]['configuration'] if ranking else None,'binary_sha256':meta['binary_sha256']}


def verify_selection(path,configuration):
    path=Path(path);record=json.loads(path.read_text());root=path.parent
    for name,digest in record.get('evidence_sha256',{}).items():
        if Path(name).name!=name or not (root/name).is_file() or suite.sha256(root/name)!=digest:return False
    if set(record.get('evidence_sha256',{}))!={'metadata.json','runs.json','images.json'}:return False
    meta=json.loads((root/'metadata.json').read_text());rows=json.loads((root/'runs.json').read_text());images=json.loads((root/'images.json').read_text())
    unchanged=meta['source_sha256']==kernel.source_manifest() and meta['binary_sha256']==suite.sha256(configuration['binary'])
    for row in rows:
        for name,digest in row.get('evidence_sha256',{}).items():
            if Path(name).name!=name or not (root/name).is_file() or suite.sha256(root/name)!=digest:return False
    actual=summarize(meta,rows,images,unchanged)
    return (actual['comparison_eligible'] and record.get('comparison_eligible') is True and record.get('selected')==actual['selected'] and
            record.get('env')==meta['configurations'][actual['selected']]==configuration['env'] and actual['binary_sha256']==record.get('binary_sha256'))


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--binary',type=Path,required=True);parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--profile',choices=['core','wide'],default='wide');parser.add_argument('--candidates',nargs='+',choices=list(CONFIGURATIONS),default=list(CONFIGURATIONS))
    parser.add_argument('--rounds',type=int,default=3);parser.add_argument('--seconds',type=float,default=2);parser.add_argument('--warmup',type=float,default=.5)
    parser.add_argument('--cooldown-timeout',type=float,default=300);parser.add_argument('--pause',type=float,default=2)
    args=parser.parse_args()
    if sys.platform!='darwin':parser.error('requires native Apple thermal monitoring')
    if not 1<=args.rounds<=30 or not all(math.isfinite(v) for v in [args.seconds,args.warmup,args.cooldown_timeout,args.pause]) or not 0<args.seconds<=3600 or not 0<=args.warmup<=120 or not 0<=args.pause<=30 or not 0<=args.cooldown_timeout<=900:parser.error('invalid limits')
    binary=args.binary.resolve();out=args.out.resolve()
    if not binary.is_file() or out.exists() and any(out.iterdir()):parser.error('missing binary or nonempty output')
    if len(set(args.candidates))!=len(args.candidates):parser.error('duplicate configuration')
    out.mkdir(parents=True,exist_ok=True);configs={n:CONFIGURATIONS[n] for n in args.candidates}
    meta={'scope':'scene_renderer_vulkan_selection','binary':str(binary),'binary_sha256':suite.sha256(binary),'source_sha256':kernel.source_manifest(),
          'profile':args.profile,'cases':scene.matrix(args.profile),'configurations':configs,'rounds':args.rounds,'seconds':args.seconds,'warmup':args.warmup,'environment':suite.environment()}
    scene.save(out/'metadata.json',meta);rows=[];images=[];errors=[];disabled=set()
    base=kernel.clean_environment(0);base['MYENGINE_PIPELINE_CACHE_DIR']=str(out/'pipeline-cache')
    def run(c,name,tag,frames,duration=0,capture=False):
        kernel.wait_nominal(out,tag,args.cooldown_timeout)
        raw=out/(tag+'.csv');thermal=out/(tag+'-thermal.json')
        command=[binary,'vulkan','--only',c['scenario'],'--count',c['count'],'--width',c['width'],'--height',c['height'],
                 '--frames',frames,'--seconds',duration,'--warmup',4,'--warmup-seconds',args.warmup,'--frame-depth',3,'--instrumentation','throughput','--raw',raw,'--thermal-log',thermal]
        cwd=suite.ROOT
        if c.get('scene'):command+=['--scene',(suite.ROOT/c['scene']).resolve()];cwd=(suite.ROOT/c['scene']).parent
        if capture:command+=['--shots',out/(tag+'-shot')]
        result=suite.execute(command,cwd=cwd,env={**base,**configs[name]},timeout=max(180,duration+120,frames/50+120))
        (out/(tag+'.log')).write_text(result.stdout+'\nSTDERR\n'+result.stderr)
        values=[json.loads(s[5:]) for s in result.stdout.splitlines() if s.startswith('JSON ')]
        if not checks.process_passed(result) or len(values)!=1:raise RuntimeError(tag+': benchmark failed')
        data=values[0];trace=json.loads(thermal.read_text());error=kernel.thermal_error(trace,'nominal',data['frames']) or suite.controlled_power_error(suite.measurement_state())
        if error:raise RuntimeError(tag+': '+error)
        if data.get('completed') is not True or data['backend']!='vulkan' or data['width']!=c['width'] or data['height']!=c['height'] or data['count']!=c['count'] or data['scenario']!=c['scenario'] or data['frames_in_flight']!=3 or data['gpu_timestamps'] or data['instrumentation']!='throughput':raise RuntimeError(tag+': fixture mismatch')
        if not duration and data['frames']!=frames:raise RuntimeError(tag+': unequal trajectory')
        scene.raw_summary(raw,data)
        return {'data':data,'thermal':trace,'effective_configuration':checks.vulkan_configuration(result.stdout+result.stderr),
                'evidence_sha256':{p.name:suite.sha256(p) for p in [raw,thermal,out/(tag+'.log')]}}
    try:
        for c in meta['cases']:
            key=c['key'];shots={}
            for name in configs:
                if name in disabled:continue
                tag=key+'-'+name+'-image';run(c,name,tag,60,capture=True);shots[name]=out/(tag+'-shot')/(c['scenario']+'.png')
            # Same backend: exact output is mandatory across configurations.
            if not shots:raise RuntimeError("no image-correct configurations")
            reference=next(iter(shots))
            for name in shots:
                comparison=suite.execute([binary,'compare',shots[reference],shots[name],'0'])
                images.append({'case':key,'configuration':name,'passed':comparison.returncode==0,'detail':comparison.stdout+comparison.stderr})
                if comparison.returncode:
                    disabled.add(name);print('EXCLUDED',name,key,'image mismatch; all its cases excluded from ranking',flush=True)
            scene.save(out/'images.json',images)
            calibration=[run(c,n,key+'-'+n+'-calibrate',120,.2)['data'] for n in configs if n not in disabled]
            static=all(d.get('workload_static') is True for d in calibration)
            frames=max(360,math.ceil(max(1000/d['frame_avg_ms'] for d in calibration)*args.seconds*1.25))
            for rep in range(args.rounds):
                names=[n for n in configs if n not in disabled];rotate=rep%len(names);names=names[rotate:]+names[:rotate]
                if rep%2:names.reverse()
                for name in names:
                    row={'case':key,'configuration':name,'round':rep,'passed':False};rows.append(row)
                    row.update(run(c,name,f'{key}-{name}-r{rep}',frames,args.seconds if static else 0));row['passed']=True
                    scene.save(out/'runs.json',rows);print(key,rep,name,round(1000/row['data']['frame_avg_ms'],2),'FPS',flush=True)
                    if args.pause:time.sleep(args.pause)
    except (OSError,ValueError,KeyError,RuntimeError,subprocess.TimeoutExpired) as error:errors.append(str(error))
    except KeyboardInterrupt:errors.append('interrupted; partial evidence retained')
    finally:
        scene.save(out/'runs.json',rows);scene.save(out/'images.json',images)
        unchanged=kernel.source_manifest()==meta['source_sha256'] and suite.sha256(binary)==meta['binary_sha256']
        result=summarize(meta,rows,images,unchanged);result['errors']=errors
        if errors:result['comparison_eligible']=result['diagnostic_passed']=False
        result['env']=configs[result['selected']] if result['selected'] else None
        result['evidence_sha256']={p.name:suite.sha256(p) for p in [out/'metadata.json',out/'runs.json',out/'images.json']}
        scene.save(out/'selection.json',result);print(json.dumps({k:result[k] for k in ['diagnostic_passed','comparison_eligible','selected','errors']}),flush=True)
    return 0 if result['diagnostic_passed'] else 1

if __name__=='__main__':sys.exit(main())
