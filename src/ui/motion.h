#pragma once

class QApplication;
class QWidget;

namespace ui {
enum class MotionOverride { System, On, Off };
// Animations follow the Windows "animation effects" switch unless an override is set.
// The override exists so tests exercise both paths on any machine.
bool motionEnabled();
void setMotionOverride(MotionOverride value);
void installMotion(QApplication &app);
void reveal(QWidget *widget);
}
