import sys
from pathlib import Path
import unittest
import copy

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import render_performance as performance


class PerformanceContractTests(unittest.TestCase):
    def test_candidate_options_do_not_modify_baseline_or_reuse_mutable_config(self):
        configs=performance.configurations('core',True)
        changed=performance.candidate_options(configs,{'MYENGINE_VK_DESCRIPTOR_MODE':'classic'})
        self.assertEqual(changed['current-vulkan']['env']['MYENGINE_VK_DESCRIPTOR_MODE'],'classic')
        self.assertEqual(changed['baseline-vulkan']['env'],{})
        self.assertEqual(configs['current-vulkan']['env'],{})

    def coverage_fixture(self):
        meta={"cases":[{"key":"a","scenario":"static"},{"key":"b","scenario":"static"}],
              "configurations":performance.configurations("integrated",True)}
        pairs=[("current-opengl","current-metal",1),("current-opengl","current-vulkan",1),
               ("current-opengl","baseline-opengl",0),("current-opengl","baseline-metal",1),
               ("current-metal","baseline-metal",0),("current-opengl","baseline-vulkan",1),
               ("current-vulkan","baseline-vulkan",0)]
        images=[{"case":case,"left":left,"right":right,"tolerance":tol,"passed":True}
                for case in ("a","b") for left,right,tol in pairs]
        return meta,images

    def test_image_graph_requires_every_case_and_backend_pair(self):
        meta,images=self.coverage_fixture()
        self.assertTrue(performance.image_coverage(meta,images)["complete"])
        for missing in range(len(images)):
            result=performance.image_coverage(meta,images[:missing]+images[missing+1:])
            self.assertFalse(result["complete"])
            self.assertEqual(result["missing"],1)

    def test_duplicate_and_reversed_image_pairs_are_rejected(self):
        meta,images=self.coverage_fixture()
        duplicate=copy.deepcopy(images[0]);duplicate["left"],duplicate["right"]=duplicate["right"],duplicate["left"]
        result=performance.image_coverage(meta,images+[duplicate])
        self.assertFalse(result["complete"])
        self.assertEqual(result["duplicates"],1)
        self.assertFalse(performance.image_coverage(meta,images[:-1]+[images[0]])["complete"])

    def test_wrong_tolerance_unknown_case_and_malformed_result_are_rejected(self):
        meta,images=self.coverage_fixture()
        for field,value in (("tolerance",1),("case","unknown"),("left","unknown"),("passed","true")):
            changed=copy.deepcopy(images);changed[2][field]=value
            self.assertFalse(performance.image_coverage(meta,changed)["complete"])
        self.assertFalse(performance.image_coverage(meta,images+[None])["complete"])
        self.assertFalse(performance.image_coverage(meta,[])["complete"])

    def test_submillisecond_regression_is_not_hidden(self):
        result = performance.regression([(.10, .112), (.11, .123), (.09, .102)])
        self.assertTrue(result["failed"])
        self.assertLess(result["delta_ms"], .05)

    def test_noisy_regression_needs_evidence(self):
        self.assertFalse(performance.regression([(1, .7), (1, 1.3), (1, 1.1)])["failed"])
        self.assertIsNone(performance.regression([(1, 2)]))

    def test_lower_confidence_bound_must_clear_25_percent(self):
        self.assertTrue(performance.performance_target([(1.3, 1)] * 6)["passed"])
        self.assertFalse(performance.performance_target([(1.1, 1), (1.5, 1)] * 3)["passed"])
        self.assertFalse(performance.performance_target([(2, 1)] * 3)["passed"])

    def test_wide_matrix_is_fixed_and_has_both_resolutions(self):
        cases = performance.matrix("proof")
        self.assertEqual(len(cases), len({case["key"] for case in cases}))
        self.assertEqual({case["width"] for case in cases}, {1280, 1920})
        self.assertTrue({"pan", "ysort", "moving_multitex", "tileedit", "ui", "scene"} <=
                        {case["scenario"] for case in cases})
        self.assertTrue(all(case["primary"] for case in cases))

    def test_submit_options_do_not_change_other_backends(self):
        configs = performance.configurations("submit", None)
        for config in configs.values():
            if config["backend"] != "vulkan": self.assertEqual(config["env"], {})


if __name__ == "__main__":
    unittest.main()
