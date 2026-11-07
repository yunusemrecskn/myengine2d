from pathlib import Path
from types import SimpleNamespace
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import render_checks as checks


class NativeResultTests(unittest.TestCase):
    def result(self,stdout='',stderr='',returncode=0):
        return SimpleNamespace(stdout=stdout,stderr=stderr,returncode=returncode)

    def test_validation_error_after_pass_line_is_not_success(self):
        result=self.result(stdout='PASS render correctness\n',stderr='[ERROR]  Vulkan validation: VUID-vkDestroyDevice-device-00378\n')
        self.assertFalse(checks.process_passed(result))
        self.assertFalse(checks.process_passed(self.result(stderr='Validation Error: [ VUID-test ]')))

    def test_expected_allocation_failures_and_performance_warnings_are_allowed(self):
        result=self.result(stdout='[ERROR] Vulkan: image allocation -> VK_ERROR_OUT_OF_HOST_MEMORY\nPASS\n',
                           stderr='[WARN] Vulkan validation: performance warning')
        self.assertTrue(checks.process_passed(result))

    def test_nonzero_exit_and_sanitizer_errors_cannot_pass(self):
        self.assertFalse(checks.process_passed(self.result(returncode=1)))
        for error in ('ERROR: AddressSanitizer: heap-use-after-free','AddressSanitizer:DEADLYSIGNAL','runtime error: signed integer overflow'):
            self.assertFalse(checks.process_passed(self.result(stderr=error)))

    def test_sampling_diagnostic_requires_actual_binary_marker(self):
        phase = '0.0009765625'
        self.assertTrue(checks.sampling_phase_matches(phase, 'RHI parity UV phase: '+phase))
        self.assertFalse(checks.sampling_phase_matches(phase, 'PASS'))
        self.assertFalse(checks.sampling_phase_matches(phase, 'RHI parity UV phase: 0'))
        self.assertFalse(checks.sampling_phase_matches('nan', 'RHI parity UV phase: nan'))
        self.assertFalse(checks.sampling_phase_matches('bad', 'RHI parity UV phase: bad'))
        self.assertFalse(checks.sampling_phase_matches('1', 'RHI parity UV phase: 1'))
        self.assertTrue(checks.sampling_phase_matches('-'+phase, 'RHI parity UV phase: -'+phase))

    def test_effective_sync2_comes_from_runtime_not_requested_label(self):
        log='Vulkan runtime: api=1.3.334, driver=MoltenVK 1.4.1, synchronization2=0, indexed=off\nVulkan frames in flight: 2\nVulkan present completion: KHR maintenance1 fences\n'
        actual=checks.vulkan_configuration(log)
        self.assertFalse(actual['synchronization2'])
        self.assertEqual(actual['frame_depth'],2)
        self.assertEqual(actual['present_completion'],'KHR maintenance1 fences')
        self.assertTrue(checks.vulkan_configuration(log.replace('synchronization2=0','synchronization2=1'))['synchronization2'])

    def test_boundary_observation_does_not_excuse_other_failures(self):
        # Actual Windows compare output includes the AssetManager preamble.
        different=self.result(returncode=1,stdout='[INFO]  AssetManager initialized.\nFARKLI test.png | 52 / 86016 piksel farkli (0.0605%), en buyuk kanal farki 46 (tolerans 1)\n')
        self.assertTrue(checks.boundary_observation('shader',different))
        self.assertFalse(checks.boundary_observation('batch',different))
        for result in (self.result(returncode=1,stdout='BOYUT FARKLI: 256x336 vs 1x1'),
                       self.result(returncode=2,stderr='Okunamadi'),self.result(returncode=-11)):
            self.assertFalse(checks.boundary_observation('shader',result))
        observation={'passed':False,'diagnostic':True}
        self.assertTrue(checks.acceptance_passed([observation,{'passed':True}]))
        self.assertFalse(checks.acceptance_passed([observation,{'passed':False}]))

    def test_missing_runtime_fields_remain_unknown(self):
        actual=checks.vulkan_configuration('PASS')
        self.assertIsNone(actual['synchronization2'])
        self.assertIsNone(actual['frame_depth'])
        self.assertEqual(actual['present_completion'],'unreported')

    def test_metal_validation_and_effective_api_are_not_inferred_from_environment(self):
        for error in ('Metal API Validation Error: stale resource','Shader Validation Error: invalid read','failed assertion `Use Residency Set Validation'):
            self.assertFalse(checks.process_passed(self.result(stderr=error)))
        self.assertTrue(checks.process_passed(self.result(stderr='Metal API Validation Enabled\nMetal GPU Validation Enabled')))
        actual=checks.metal_configuration('Metal runtime: api=legacy, requested=auto, depth=2, auto_promotion=pending-validation')
        self.assertEqual(actual,{'api':'legacy','requested':'auto','frame_depth':2})
        self.assertEqual(checks.metal_configuration('PASS')['api'],'unreported')

    def test_experimental_metal_paths_require_runtime_proof(self):
        requested={'MYENGINE_METAL_API':'metal4','MYENGINE_METAL_SPRITE_FETCH':'linear','MYENGINE_METAL_BLOOM':'raster'}
        old=checks.metal_configuration('Metal runtime: api=metal4, requested=metal4, depth=3')
        self.assertIsNotNone(checks.metal_request_error(requested,old))
        actual=checks.metal_configuration('Metal runtime: api=metal4, requested=metal4, depth=3\nMetal sprite fetch: linear\nMetal bloom path: raster\n')
        self.assertIsNone(checks.metal_request_error(requested,actual))
        self.assertIsNotNone(checks.metal_request_error({**requested,'MYENGINE_METAL_BLOOM':'compute'},actual))
        self.assertIsNotNone(checks.metal_request_error({'MYENGINE_METAL_TRANSFERS':'native'},actual))
        native=checks.metal_configuration('Metal frame transfers: native')
        self.assertIsNone(checks.metal_request_error({'MYENGINE_METAL_TRANSFERS':'native'},native))
        self.assertIsNotNone(checks.metal_request_error({'MYENGINE_METAL_TRANSFERS':'legacy'},native))


if __name__=='__main__': unittest.main()
