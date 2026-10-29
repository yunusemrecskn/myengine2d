import copy
import csv
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import math

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import metal_scene_compare as compare


class MetalSceneContractTests(unittest.TestCase):
    def setUp(self):
        # Bootstrap statistics already have independent tests. Contract tests
        # exercise coverage/regression gates without millions of resamples.
        def bounded(ratios):
            values=list(ratios)
            return math.exp(sum(math.log(v) for v in values)/len(values)),min(values),max(values)
        self.bootstrap=patch.object(compare.suite,'bootstrap_ratio',side_effect=bounded)
        self.bootstrap.start();self.addCleanup(self.bootstrap.stop)

    def test_wide_and_sustained_matrices_cannot_drop_real_scenes(self):
        wide=compare.matrix('wide');hot=compare.matrix('sustained')
        self.assertEqual(len(wide),42);self.assertEqual(len(hot),8)
        self.assertEqual(len({c['key'] for c in wide}),42)
        self.assertEqual({c['width'] for c in wide},{1280,1920,3840})
        self.assertEqual(sum(c['scenario']=='scene' for c in wide),6)
        self.assertEqual(sum(c['scenario']=='scene' for c in hot),2)

    def fixture(self):
        data={'scenario':'moving','timed_start_frame':4,'frames':4,'elapsed_ms':12.,'frame_loop_ms':10.,'drain_ms':2.,
              'frame_avg_ms':3.,'frame_p95_ms':3.85,'frame_p99_ms':3.97}
        rows=[{'scenario':'moving','frame_id':str(i+5),'frame_ms':str(i+1),'end_ms':'0.001','wall_end_ms':str((i+1)*(i+2)/2)} for i in range(4)]
        return data,rows

    def write(self,path,rows):
        with path.open('w') as f:
            writer=csv.DictWriter(f,fieldnames=['scenario','frame_id','frame_ms','end_ms','wall_end_ms']);writer.writeheader();writer.writerows(rows)

    def test_scene_uses_wall_end_and_interpolation_and_keeps_drain(self):
        data,rows=self.fixture()
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'frames.csv';self.write(p,rows);result=compare.raw_summary(p,data)
        self.assertEqual(sum(q['frames'] for q in result['windows']),4)
        self.assertEqual(result['windows'][-1]['end_ms'],12)
        self.assertTrue(result['drain_included'])

    def test_missing_or_reordered_frames_and_forged_percentiles_fail(self):
        data,rows=self.fixture()
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'frames.csv'
            for malformed in (rows[:-1],[rows[1],rows[0],*rows[2:]]):
                self.write(p,malformed)
                with self.assertRaises(ValueError):compare.raw_summary(p,data)
            self.write(p,rows);changed={**data,'frame_p95_ms':3.}
            with self.assertRaises(ValueError):compare.raw_summary(p,changed)
            changed={**data,'frame_avg_ms':2.5}
            with self.assertRaises(ValueError):compare.raw_summary(p,changed)

    def acceptance_fixture(self):
        cases=compare.matrix('wide');configs={'candidate':{'backend':'metal'},'baseline':{'backend':'metal'},'vulkan':{'backend':'vulkan'}}
        meta={'cases':cases,'configurations':configs,'candidate':'candidate','baseline':'baseline','vulkan':'vulkan',
              'rounds':6,'warmup':2,'protocol':'nominal','vulkan_selection_verified':True}
        rows=[{'case':c['key'],'configuration':n,'round':r,'passed':True,
               'data':{'elapsed_ms':12000,'frame_avg_ms':1 if n=='candidate' else 1.3,'frame_p95_ms':1,'frame_p99_ms':1}}
              for c in cases for n in configs for r in range(6)]
        images=[{'case':c['key'],'left':a,'right':b,'tolerance':compare.image_tolerance(c,configs,a,b),'passed':True} for c in cases
                for a,b in [('candidate','baseline'),('candidate','vulkan'),('baseline','vulkan')]]
        return meta,rows,images

    def test_full_acceptance_needs_all_cases_images_provenance_and_selected_reference(self):
        m,r,i=self.acceptance_fixture();self.assertTrue(compare.summarize(m,r,i,True)['accepted'])
        self.assertFalse(compare.summarize(m,r[:-1],i,True)['accepted'])
        self.assertFalse(compare.summarize(m,r,i[:-1],True)['accepted'])
        self.assertFalse(compare.summarize(m,r,i,False)['accepted'])
        self.assertFalse(compare.summarize({**m,'vulkan_selection_verified':False},r,i,True)['accepted'])
        self.assertFalse(compare.summarize(m,r,i+[i[0]],True)['accepted'])
        changed=copy.deepcopy(i);changed[0]['tolerance']=1
        self.assertFalse(compare.summarize(m,r,changed,True)['accepted'])

    def test_one_scene_p99_regression_cannot_hide_in_average_gain(self):
        m,r,i=self.acceptance_fixture()
        for row in r:
            if row['case']==m['cases'][0]['key'] and row['configuration']=='candidate':row['data']['frame_p99_ms']=1.2
        result=compare.summarize(m,r,i,True)
        self.assertFalse(result['accepted']);self.assertTrue(result['regressions'])

    def test_metal4_gain_requires_comparison_with_optimized_legacy(self):
        m,r,i=self.acceptance_fixture()
        self.assertFalse(compare.summarize(m,r,i,True)['metal4_legacy_gain_confirmed'])
        m['optimized_legacy']='optimized';m['configurations']['optimized']={'backend':'metal'}
        for c in m['cases']:
            for round in range(m['rounds']):
                r.append({'case':c['key'],'configuration':'optimized','round':round,'passed':True,
                          'data':{'elapsed_ms':12000,'frame_avg_ms':1,'frame_p95_ms':1,'frame_p99_ms':1}})
            for name in ('candidate','baseline','vulkan'):
                i.append({'case':c['key'],'left':name,'right':'optimized','tolerance':compare.image_tolerance(c,m['configurations'],name,'optimized'),'passed':True})
        self.assertTrue(compare.summarize(m,r,i,True)['accepted'])
        self.assertFalse(compare.summarize(m,r,i,True)['metal4_legacy_gain_confirmed'])
        for row in r:
            if row['configuration']=='optimized':row['data']['frame_avg_ms']=1.02
        self.assertTrue(compare.summarize(m,r,i,True)['metal4_legacy_gain_confirmed'])


if __name__=='__main__':unittest.main()
