from pathlib import Path
import copy
import sys
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import vulkan_scene_select as selection
import metal_scene_compare as scene

class SelectionTests(unittest.TestCase):
    def fixture(self):
        cases=scene.matrix('wide')
        meta={'cases':cases,'configurations':{'driver':{},'fast':{}},'rounds':3,'seconds':2,'warmup':.5,'profile':'wide','binary_sha256':'abc'}
        rows=[{'case':c['key'],'configuration':n,'round':r,'passed':True,'data':{'frame_avg_ms':2 if n=='driver' else 1}}
              for c in cases for n in meta['configurations'] for r in range(3)]
        images=[{'case':c['key'],'configuration':n,'passed':True} for c in cases for n in meta['configurations']]
        return meta,rows,images
    def test_complete_independent_wide_selection(self):
        m,r,i=self.fixture();result=selection.summarize(m,r,i,True)
        self.assertTrue(result['comparison_eligible']);self.assertEqual(result['selected'],'fast')
    def test_partial_stale_or_short_measurements_do_not_prove_reference(self):
        m,r,i=self.fixture()
        for args in [(m,r[:-1],i,True),(m,r,i,False),({**m,'profile':'core'},r,i,True),({**m,'seconds':.5},r,i,True)]:
            self.assertFalse(selection.summarize(*args)['comparison_eligible'])
    def test_image_error_excludes_the_entire_configuration(self):
        m,r,i=self.fixture();i[1]['passed']=False
        result=selection.summarize(m,r,i,True)
        self.assertTrue(result['comparison_eligible']);self.assertEqual(result['selected'],'driver')
        self.assertEqual(result['excluded_configurations'],['fast'])
        self.assertEqual(len(result['ranking']),1)
    def test_missing_image_cannot_win(self):
        m,r,i=self.fixture();i=[v for v in i if v['configuration']!='fast']
        self.assertEqual(selection.summarize(m,r,i,True)['selected'],'driver')
    def test_duplicate_measurement_is_not_extra_confidence(self):
        m,r,i=self.fixture();r.append(copy.deepcopy(r[-1]))
        self.assertFalse(selection.summarize(m,r,i,True)['comparison_eligible'])
if __name__=='__main__':unittest.main()
