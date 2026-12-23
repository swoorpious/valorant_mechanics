// Copyright 2025 swaroop. Personal Unreal Engine project inspired by VALORANT.


#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Val_WeaponFireConfig.h"
#include "ValorantMechanics/Core/Shared/SocketData.h"
#include "ValorantMechanics/Core/Shared/WeaponProperties.h"
#include "WeaponDelegates.h"

#include "UObject/Interface.h"

#include "CommonWeapon.generated.h"


class AVal_Character;
class UVal_LocalPlayerSubsystem;
class UVal_WeaponFireConfig;
class UVal_WeaponSFXConfig;
class UVal_WeaponAnimConfig;
class USoundCue;
class USoundBase;
class UVal_WeaponAnimInstace;



UINTERFACE(MinimalAPI, Blueprintable)
class UWeaponInputReceiver : public UInterface
{
    GENERATED_BODY()
};


class IWeaponInputReceiver
{
    GENERATED_BODY()
    
public:
    
    virtual void fireStart() = 0; // primary action key down
    virtual void fireEnd() = 0; // primary action key up
    
    virtual void altFireStart() = 0; // secondary action key down
    virtual void altFireEnd() = 0; // secondary action key up
    
    virtual void tryWeaponReload() = 0 ;

    virtual bool tryWeaponPickUp(AVal_Character* ownerCharacter) = 0;
    virtual bool tryWeaponDrop() = 0;
    virtual bool trySwitchFireMode(EFireMode newMode) = 0;
};




UCLASS()
class VALORANTMECHANICS_API ACommonWeapon : public AActor, public IWeaponInputReceiver
{
    GENERATED_BODY()

public:
    ACommonWeapon();

#pragma region UPROPERTY_DECLARATIONS
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Body")
    TObjectPtr<USkeletalMeshComponent> weaponMesh = nullptr;
    
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Weapon|Body")
    TObjectPtr<USceneComponent> leftHandIK;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Body")
    TObjectPtr<UStaticMeshComponent> magazineMesh = nullptr;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Body")
    TObjectPtr<UStaticMeshComponent> extraMagazineMesh = nullptr;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Body")
    TObjectPtr<UStaticMeshComponent> scopeMesh = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Weapon|Body", meta = (AllowPrivateAccess = "true"))
    float targetFOV = 60.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Weapon|Body", meta = (AllowPrivateAccess = "true"))
    float targetRenderScaleInDepth = 0.1f;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Body")
    TObjectPtr<class UBoxComponent> collisionBox = nullptr;


    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Particles")
    TObjectPtr<class UNiagaraSystem> bulletTracer = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Particles")
    TObjectPtr<UNiagaraSystem> muzzleParticle = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Particles")
    TObjectPtr<UNiagaraSystem> muzzleSmokeParticle = nullptr;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Particles")
    TObjectPtr<UNiagaraSystem> impactParticle = nullptr;
    


#pragma endregion UPROPERTY_DECLARATIONS

#pragma region PUBLIC_GETTER_FUNCTIONS
    UFUNCTION(BlueprintType, BlueprintPure, Category="Weapon")
    USceneComponent* getLeftHandIKComponent() const;

    UFUNCTION(BlueprintType, BlueprintPure, Category="Weapon")
    UVal_WeaponFireConfig* getWeaponFireConfig() const;

    EWeaponType getWeaponType() const;
    EWeaponPickupType getWeaponPickupType() const;
    UVal_WeaponAnimConfig* getAnimAsset() const;
    EFireMode getWeaponFireMode() const;
    float getWeaponRunSpeed();
    float getWeaponWalkSpeed();

    // picks a random entry out of _sfxConfig->attack
    UFUNCTION(BlueprintType, BlueprintPure, Category="Weapon")
    USoundBase* getRandomAttackSound() const;

    bool canDrop() const { return _weaponPickupType != EWeaponPickupType::NonPickupable; }

    /*
     * canAltFire: _weaponConfig->canAltFire
     * canADS: _weaponConfig->canADS
     */
    bool canAltFire() const { return _weaponConfig && _weaponConfig->canAltFire; }
    bool canADS() const { return _weaponConfig && _weaponConfig->canADS; }

    // the recoil currently VISIBLE on screen (lerped) - exposed so the character
    // can re-add it on top of fresh mouse input in AddLookInput(), otherwise
    // moving the mouse mid-spray would visually cancel the current kick
    FVector2D getCurrentRecoilVisualOffset() const { return _recoilAppliedOffset; }
#pragma endregion //PUBLIC_GETTER_FUNCTIONS

    // fireStart() will only shoot one bullet for manual weapons
    virtual void fireStart() override;
    virtual void fireEnd() override;

    /**
     * if the weapon has both canAltFire and canADS, the function will cause the weapon to switch to alt fire mode.
     * if the weapons only has canAltFire, the function will just alt fire. 
     */
    virtual void altFireStart() override { }
    virtual void altFireEnd() override { }

    virtual void tryWeaponReload() override;

    virtual bool tryWeaponPickUp(AVal_Character* ownerCharacter) override;
    virtual bool tryWeaponDrop() override;
    virtual bool trySwitchFireMode(EFireMode newMode) override;
    virtual void weaponEquip(EEquipType type);
    virtual void weaponUnequip();
    
    
    UFUNCTION(BlueprintImplementableEvent, meta=(DisplayName="Weapon Equipped"))
    void receiveOnWeaponEquipped();
    UFUNCTION(BlueprintImplementableEvent, meta=(DisplayName="Weapon Reloaded"))
    void receiveOnWeaponReloaded();
    UFUNCTION(BlueprintImplementableEvent, meta=(DisplayName="Weapon Bullet Shot"))
    void receiveOnBulletShot(bool hitSomething, FHitResult HitResult);
    
    
protected:
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaTime) override;

    /**
     * can call multiple times in one fire shot
     * for example a shot gun
     * 
     * add bullet error here by casting to the player character/controller
     */
    UFUNCTION(BlueprintCallable, Category="Weapon")
    virtual void _shootBullet(const FVector2D& spreadOffset = FVector2D::ZeroVector);
    
    UFUNCTION(BlueprintCallable, Category="Weapon")
    virtual void _perGunShootBullet();
    
    bool _canFire() const;
    bool _isWeaponOnCooldown() const;
    float _getCooldownRemaining() const; // seconds until the next bullet is allowed, 0 = ready
    float _getFireInterval() const;      // gap between bullets for the auto-fire loop

    // override points for derived weapons - base class gives the common behavior,
    // subclasses only need to override the ones they actually want to change.
    virtual void _onWeaponEquipped();
    virtual void _onWeaponReloaded();

    // called once per _shootBullet(), after the trace has resolved. base
    // implementation just plays the shot sfx - override to react to
    // bHitSomething differently (hit-confirm sound, extra vfx, etc).
    virtual void _onBulletShot(bool bHitSomething);

    void _updateState(EWeaponState newState);
    void _broadcastAssetChanged();

    // recoil: _recoilTargetOffset is the exact, instant amount (what bullets
    // actually use); _recoilAppliedOffset is what's currently shown on screen,
    // lerping toward the target every tick. 
    //
    // _updateRecoilVisual() owns that lerp and the post-release decay of the target
    // back to zero.
    void _updateRecoilVisual(float DeltaTime);
    void _resetRecoil();
    FVector _getAimDirectionForShot(const FVector2D& spreadOffset) const;

    void _reduceMagAmmoCount(uint8 count);
    void _reduceMagCount(uint8 count);

    UPROPERTY(BlueprintReadOnly, Category="Weapon", meta=(DisplayName="Last Bullet Hit Result"))
    FHitResult hit;
    
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon", meta=(DisplayName="Weapon Fire Config")) 
    TObjectPtr<UVal_WeaponFireConfig> _weaponConfig;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon", meta = (DisplayName = "SFX Data Asset"))
    TObjectPtr<UVal_WeaponSFXConfig> _sfxConfig;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon", meta = (DisplayName = "Animation Data Asset"))
    TObjectPtr<UVal_WeaponAnimConfig> _animConfig;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Weapon|Body|Sockets")
    FWeaponSocketData _socketData;

    UFUNCTION(BlueprintCallable, BlueprintCallable, Category="Weapon|Helpers")
    FVector _viewModelWPO(const FVector worldPos) const;
    
    /**
     * Returns the point on the camera->WPO ray at the real bone's depth.
     * It lands on the same screen pixel as the WPO bone, but sits at a sane world position.
     */
    UFUNCTION(BlueprintCallable, BlueprintCallable, Category="Weapon|Helpers")
    FVector _alignPosToWPO(const FVector worldPosOfBone) const;
    
    /*
     * properties meant to be set within the child classes 
     * Melee, Secondary, and Primary weapon type only
     */
    EWeaponType _weaponType; // variables initialized in derived class constructors
    EWeaponPickupType _weaponPickupType;
    EWeaponState _weaponState = EWeaponState::None;
    
    bool _isADS = false;
    bool _isFireHeld = false;
    bool _isEquipActive_ = false;
    
    // exponential function accumulates heat per bullet fire
    int _heatAccumulated = 0;

    UPROPERTY(BlueprintReadOnly, meta=(DisplayName="Owning Character")) 
    TObjectPtr<AVal_Character> _ownerCharacter_ = nullptr;
    
    TObjectPtr<UVal_WeaponAnimInstace> _weaponAnimInst = nullptr;
    
private:
    FTimerHandle _timerHandle_handleRefire_;
    FTimerHandle _timerHandle_handleEquip_;
    FTimerHandle _timerHandle_handleReload_;
    FTimerHandle _timerHandle_handleRecoilReset_;

    double _lastShotTime = 0.0;
    double _nextShotTime = 0.0;
    
    
    UFUNCTION(CallInEditor, Category = "Weapon|Body")
    void _setupAttachments_() const;
    void _preloadAttackSounds_(bool bSynchronous) const;

    uint8 _currMagAmmoCount_ = 0;
    uint8 _currMagCount_ = 0;
    
    /**
     * the spray's bullet counter, in bullets. floor(_bulletHeat) is the index
     * into the staged patterns (_weaponConfig->recoilPattern / bulletSpreadPattern):
     *      Controlled[0..C) -> Growing[0..G) -> Saturated, wrapping on its own size forever.
     *
     * +1 for every bullet shot.
     *
     * cools down in _updateRecoilVisual():
     *   automatic: gradually once the trigger is released or the gun can't fire
     *      (empty/reloading) - Saturated -> Growing -> Controlled, taking
     *      recoilResetDuration to drain the whole Controlled+Growing span
     *   semi/manual: back to 0 once recoilResetDuration has passed since the last bullet
     */
    float _bulletHeat = 0.f;

    FVector2D _recoilTargetOffset = FVector2D::ZeroVector;
    FVector2D _lastRecoilMovementJitter = FVector2D::ZeroVector;
    FVector2D _recoilAppliedOffset = FVector2D::ZeroVector;
    
    /*
     * methods/properties for rendering on top
     *
     * @param isPickup
     * if true, will apply targetFOV and targetRenderScaleInDepth
     * if false, will reset to 90.f, and 1.f
     */
    UPROPERTY()
    UMaterialInstanceDynamic* _midBody_ = nullptr;

    UPROPERTY()
    UMaterialInstanceDynamic* _midMag_ = nullptr;

    UPROPERTY()
    UMaterialInstanceDynamic* _exMidMag_ = nullptr;

    UPROPERTY()
    UMaterialInstanceDynamic* _midScope_ = nullptr;
    
    void _applyRenderOnTopParams_(bool isPickup);
    
};


#pragma region derived weapons
UCLASS()
class VALORANTMECHANICS_API ATacticalKnife : public ACommonWeapon
{
    GENERATED_BODY()

public:
    ATacticalKnife();

};


UCLASS()
class VALORANTMECHANICS_API ASecondaryWeapon : public ACommonWeapon
{
    GENERATED_BODY()

public:
    ASecondaryWeapon();

};


UCLASS()
class VALORANTMECHANICS_API APrimaryWeapon : public ACommonWeapon
{
    GENERATED_BODY()

public:
    APrimaryWeapon();

};

#pragma endregion 