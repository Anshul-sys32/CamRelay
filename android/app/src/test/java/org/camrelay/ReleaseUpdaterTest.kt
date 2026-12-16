package org.camrelay

import org.junit.Test
import org.junit.Assert.*

class ReleaseUpdaterTest {
    @Test fun versions(){
        assertTrue(ReleaseUpdater.newer("v0.1.10","0.1.9"))
        assertFalse(ReleaseUpdater.newer("v0.1.9","0.1.10"))
        assertFalse(ReleaseUpdater.newer("v0.1.9","0.1.9"))
        assertNull(ReleaseUpdater.version("v0.1.9/../"))
        assertNull(ReleaseUpdater.version("v0.1.9-rc"))
    }
    @Test fun checksums(){
        val name=ReleaseUpdater.APK
        assertEquals("CamRelay-Android-release.apk",name)
        val hash="a".repeat(64)
        val line="$hash  $name\n"
        assertEquals(hash,ReleaseUpdater.digest(line,name))
        assertNull(ReleaseUpdater.digest(line+line,name))
        assertNull(ReleaseUpdater.digest("$hash  other.apk",name))
        assertNull(ReleaseUpdater.digest("z".repeat(64)+"  "+name,name))
    }
}
