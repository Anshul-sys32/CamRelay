import unittest
from server import Room


class RoomTests(unittest.TestCase):
    def setUp(self):
        self.room = Room()
        self.offer = {"type": "offer", "sdp": "v=0", "speakerMid": "1"}
        self.answer = {"type": "answer", "sdp": "v=0"}

    def test_role_authentication(self):
        self.assertNotEqual(self.room.tokens["pc"], self.room.tokens["phone"])
        for role, token in self.room.tokens.items():
            self.assertEqual(self.room.role("Bearer " + token), role)
        self.assertIsNone(self.room.role("Bearer invalid"))
        self.assertIsNone(self.room.role(""))

    def test_exchange(self):
        self.assertIsNone(self.room.get("pc"))
        self.room.put("phone", self.offer)
        self.assertEqual(self.room.get("pc"), self.offer)
        self.room.put("pc", self.answer)
        self.assertEqual(self.room.get("phone"), self.answer)

    def test_role_and_order(self):
        for role, message in [("pc", self.offer), ("phone", self.answer), ("pc", self.answer)]:
            with self.assertRaises(ValueError):
                self.room.put(role, message)

    def test_duplicates(self):
        self.room.put("phone", self.offer)
        with self.assertRaises(ValueError):
            self.room.put("phone", self.offer)
        self.room.put("pc", self.answer)
        with self.assertRaises(ValueError):
            self.room.put("pc", self.answer)

    def test_malformed(self):
        for bad in [[], {}, {"type": "offer", "sdp": ""}, {"type": "offer", "sdp": 5}, {"type": "offer", "sdp": "v=0", "speakerMid": 4}]:
            with self.assertRaises(ValueError):
                self.room.put("phone", bad)


if __name__ == "__main__":
    unittest.main()
