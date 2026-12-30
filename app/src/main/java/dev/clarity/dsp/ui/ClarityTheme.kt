package dev.clarity.dsp.ui

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.sp

private val ClarityColors = darkColorScheme(
    primary = Color(0xFF8FD3FF),
    onPrimary = Color(0xFF00344E),
    primaryContainer = Color(0xFF12384F),
    onPrimaryContainer = Color(0xFFCDE9FF),
    secondary = Color(0xFFFFC86B),
    onSecondary = Color(0xFF3F2E00),
    tertiary = Color(0xFF9BE8C6),
    onTertiary = Color(0xFF00382A),
    background = Color(0xFF0B0F14),
    onBackground = Color(0xFFE3EAF1),
    surface = Color(0xFF121821),
    onSurface = Color(0xFFE3EAF1),
    surfaceVariant = Color(0xFF1C242E),
    onSurfaceVariant = Color(0xFF9FB0C0),
    error = Color(0xFFFFB4AB),
    onError = Color(0xFF690005),
    outline = Color(0xFF3B4754),
)

private val ClarityTypography = Typography(
    titleLarge = TextStyle(fontFamily = FontFamily.SansSerif, fontSize = 22.sp, letterSpacing = 0.2.sp),
    titleMedium = TextStyle(fontFamily = FontFamily.SansSerif, fontSize = 18.sp),
    titleSmall = TextStyle(fontFamily = FontFamily.SansSerif, fontSize = 15.sp, letterSpacing = 0.4.sp),
    bodyMedium = TextStyle(fontFamily = FontFamily.SansSerif, fontSize = 14.sp),
    bodySmall = TextStyle(fontFamily = FontFamily.SansSerif, fontSize = 12.sp),
    labelMedium = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 12.sp),
    labelSmall = TextStyle(fontFamily = FontFamily.SansSerif, fontSize = 11.sp, letterSpacing = 0.3.sp),
)

@Composable
fun ClarityTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = ClarityColors, typography = ClarityTypography, content = content)
}
