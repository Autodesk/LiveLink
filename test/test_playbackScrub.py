import json
import tempfile
import unittest
from pathlib import Path

import maya.cmds as cmds
from utils import loadPlugins, setUpTest


class PlaybackScrubTests(unittest.TestCase):
    def setUp(self):
        setUpTest()
        cmds.file(new=True, force=True)
        cmds.currentUnit(time="film")
        loadPlugins()
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.addCleanup(cmds.file, new=True, force=True)

    def add_subjects(self, *nodes):
        cmds.LiveLinkChangeSource(2)
        cmds.select(list(nodes), replace=True)
        cmds.LiveLinkAddSelection()

    def read_export(self, node, frame=None):
        cmds.select(node, replace=True)
        path = Path(self.folder.name) / ("static.json" if frame is None else f"frame-{frame}.json")
        if path.exists():
            path.unlink()
        if frame is None:
            cmds.LiveLinkExportStaticData(str(path))
        else:
            cmds.currentTime(frame)
            cmds.LiveLinkExportFrameData(str(path), frame)
        return json.loads(path.read_text())

    def test_camera_and_skeleton_follow_backward_scrub_and_loop(self):
        root = cmds.joint(name="ScrubRoot")
        cmds.joint(name="ScrubTip", position=(3, 0, 0))
        camera, shape = cmds.camera(name="ScrubShot")
        for frame, distance, lens in ((1, 2, 35), (80, 15, 48), (220, 44, 60)):
            cmds.setKeyframe(root, attribute="translateX", time=frame, value=distance)
            cmds.setKeyframe(shape, attribute="focalLength", time=frame, value=lens)
        self.add_subjects(root, camera)
        static = self.read_export(root)
        self.read_export(camera)
        self.assertEqual(len(static[root][1]["BoneHierarchy"]), 2)
        for frame, distance in ((1, 2), (220, 44), (80, 15), (1, 2)):
            with self.subTest(frame=frame):
                skeleton = self.read_export(root, frame)[root]
                shot = self.read_export(camera, frame)[camera]
                for sample in (skeleton, shot):
                    self.assertAlmostEqual(sample[1]["Time"], frame / 24, places=4)
                bones = skeleton[2]["BoneTransforms"]
                self.assertEqual(len(bones), 2)
                self.assertAlmostEqual(bones[0]["L"][0], distance, places=4)
                self.assertAlmostEqual(shot[2]["FieldOfView"],
                                       cmds.camera(shape, query=True, horizontalFieldOfView=True), places=3)

    def test_reusing_subject_name_refreshes_skeleton_after_scene_change(self):
        for count in (3, 2):
            cmds.file(new=True, force=True)
            root = cmds.joint(name="ReusedRoot")
            for index in range(1, count):
                cmds.joint(name=f"Link{index}", position=(index, 0, 0))
            self.add_subjects(root)
            self.assertEqual(len(self.read_export(root)[root][1]["BoneHierarchy"]), count)
            self.assertEqual(len(self.read_export(root, 1)[root][2]["BoneTransforms"]), count)
